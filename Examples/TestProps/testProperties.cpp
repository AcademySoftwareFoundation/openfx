// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

/** @file testProperties.cpp OFX test plugin which logs all properties
    in various actions.

    It also reports, in log lines starting "host support:", features on which
    hosts differ: which spatial double types and default coordinate systems
    the host accepts, where a project-relative default lands, whether the
    host has StrChoice parameters, which optional suites it has, how it
    interpolates and edits keyframes, which thread InstanceChanged runs on,
    and, from the first render, the clips' properties, the images' regions in
    canonical coordinates and pixels, and which way their rows run in memory.

    TestProps logs each problem it finds and carries on, so one log shows
    everything a host does: a missing suite or a property the host fails to
    read is logged, and the checks go on. An action fails only where
    TestProps cannot go on (a null handle, or a host without the property or
    image effect suite), or where string-audit-fail asks for that.

    Uses openfx::Logger for logging. The [plugin] section of the test
    configuration file (TestHost/include/ofxtest/Config.h), which the
    OPENFX_TEST_CONFIG environment variable gives, sets:

      log = "debug" | "info" | "warning" | "error" | "off"
      log-file = "path"   append the log to this file instead of standard output
      string-audit = "entry-call" | "same-value" | "next-call"
          check that the host keeps every string it returns for as long as
          that rule from OpenFX issue #273 says (ofxtest/StringAudit.h)
      string-audit-fail = true
          also fail each action during which a string expired early
      test-param-animation = false
          skip the keyframe test, for a host whose parameter suite can't cope
          with it
*/
#include "myhost/myhostPropsMetadata.h"  // openfx-cpp/examples/host-specific-props: ensure the example compiles
#include "ofxColour.h"
#include "ofxDrawSuite.h"
#include "ofxGPURender.h"
#include "ofxImageEffect.h"
#include "ofxMemory.h"
#include "ofxMessage.h"
#include "ofxMultiThread.h"
#include "ofxOld.h"  // the normalised double types, which some hosts still need
#include "ofxParametricParam.h"
#include "ofxProgress.h"
#include "ofxTimeLine.h"
#include "ofxtest/Config.h"
#include "ofxtest/StringAudit.h"
#include "openfx/ofxLog.h"
#include "openfx/ofxPropsAccess.h"
#include "openfx/ofxPropsBySet.h"
#include "openfx/ofxPropsMetadata.h"
#include "openfx/ofxStatusStrings.h"
#include "openfx/plugin/ofxPropSetAccessors.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

using namespace openfx;  // for props access

// Plugin identification
static constexpr const char* kPluginName = "PropertyTester";

static OfxHost* gHost;
// The suites without which TestProps can check nothing; Load fails without them.
static OfxImageEffectSuiteV1* gEffectSuite;
static OfxPropertySuiteV1* gPropSuite;
// Null if the host doesn't have it, and then the parameter checks are skipped.
static OfxParameterSuiteV1* gParamSuite;
// Fetched to exercise the host, not used by this plugin; null if the host
// doesn't have them.
[[maybe_unused]] static OfxMemorySuiteV1* gMemorySuite;
[[maybe_unused]] static OfxMultiThreadSuiteV1* gThreadSuite;
[[maybe_unused]] static OfxMessageSuiteV1* gMessageSuite;

////////////////////////////////////////////////////////////////////////////////
// Fetches a suite, logging it if the host doesn't have it.
static const void* fetchSuite(const char* suiteName, int suiteVersion, bool required) {
  const void* suite = gHost->fetchSuite(gHost->host, suiteName, suiteVersion);
  if (!suite && required)
    Logger::error("Could not fetch the mandatory suite '{}' version {}", suiteName,
                  suiteVersion);
  else if (!suite)
    Logger::warn("Could not fetch the optional suite '{}' version {}", suiteName,
                 suiteVersion);
  return suite;
}

// ========================================================================
// Read all props in a prop set
// ========================================================================

// Each string is copied as soon as it is read, because under the strictest
// lifetime proposed for the host's strings (OpenFX issue #273), a string
// expires at the next string-returning call.
using PropValue = std::variant<int, double, std::string, void*>;

struct PropRecord {
  const PropDef& def;
  std::vector<PropValue> values;
};

// Reads the first count values of a property; throws if the host refuses any
// of them.
static void readValues(PropertyAccessor& accessor, const PropDef& def, int count,
                       std::vector<PropValue>& values) {
  values.clear();
  values.reserve(count);

  // Read all values based on the primary type
  PropType primaryType = def.supportedTypes[0];

  for (int i = 0; i < count; ++i) {
    if (primaryType == PropType::Int || primaryType == PropType::Bool) {
      values.push_back(accessor.getRaw<int>(def.name, i));
    } else if (primaryType == PropType::Double) {
      values.push_back(accessor.getRaw<double>(def.name, i));
    } else if (primaryType == PropType::String || primaryType == PropType::Enum) {
      const char* raw = accessor.getRaw<const char*>(def.name, i);
      if (!raw)
        Logger::warn("Property '{}' value {} is a null string, returned with kOfxStatOK",
                     def.name, i);
      std::string strValue = raw ? raw : "";
      values.push_back(strValue);

      // Validate enum values against spec
      if (primaryType == PropType::Enum && !def.enumValues.empty()) {
        bool valid = false;
        for (auto validValue : def.enumValues) {
          if (strValue == validValue) {
            valid = true;
            break;
          }
        }
        if (!valid) {
          Logger::warn("Property '{}' has invalid enum value '{}' (not in spec)",
                       def.name, strValue);
          // Log valid values for debugging
          std::string validValues;
          for (size_t j = 0; j < def.enumValues.size(); ++j) {
            if (j > 0)
              validValues += ", ";
            validValues += def.enumValues[j];
          }
          Logger::warn("  Valid values are: {}", validValues);
        }
      }
    } else if (primaryType == PropType::Pointer) {
      values.push_back(accessor.getRaw<void*>(def.name, i));
    }
  }
}

// Fills in values and returns true if property exists, false (and no values) otherwise
bool readProperty(PropertyAccessor& accessor, const PropDef& def,
                  std::vector<PropValue>& values) {
  values.clear();
  if (!accessor.exists(def.name))
    return false;
  readValues(accessor, def, accessor.getDimensionRaw(def.name), values);
  return true;
}

// Whether a property that the host reports with dimension 0 still reads as many
// values as its definition has. If it does, only the host's dimension is wrong.
static bool readsDespiteDimension0(PropertyAccessor& accessor, const PropDef& def,
                                   std::vector<PropValue>& values) {
  try {
    readValues(accessor, def, def.dimension, values);
    return true;
  } catch (const std::exception&) {
    values.clear();
    return false;
  }
}

std::vector<PropRecord> getAllPropertiesOfSet(PropertyAccessor& accessor,
                                              const char* propertySetName) {
  std::vector<PropRecord> result;

  // Find the property set in the map
  auto setIt = prop_sets.find(propertySetName);
  if (setIt == prop_sets.end()) {
    Logger::error("Property set not found: {}", propertySetName);
    return {};
  }

  // Read each property and push onto result. A property that the host fails
  // to read is logged, and the rest are still read.
  for (const auto& prop : setIt->second) {
    std::vector<PropValue> values;
    try {
      if (readProperty(accessor, prop.def, values))
        result.push_back({prop.def, std::move(values)});
      else if (!prop.host_optional)  // an optional property may be absent
        Logger::warn("Property not found: {}.{}", propertySetName, prop.def.name);
    } catch (const std::exception& e) {
      Logger::warn("Property unreadable: {}.{}: {}", propertySetName, prop.def.name,
                   e.what());
    }
  }
  return result;
}

// Property values as text, separated by commas.
static std::string formatValues(const std::vector<PropValue>& values) {
  std::ostringstream buf;
  for (size_t i = 0; i < values.size(); ++i) {
    if (i > 0)
      buf << ",";
    std::visit([&buf](const auto& value) { buf << value; }, values[i]);
  }
  return buf.str();
}

/**
 * Log all property values gotten from getAllPropertiesOfSet()
 */
void logPropValues(const std::string_view setName, const std::vector<PropRecord>& props) {
  Logger::info("Properties for {}", setName);
  for (const auto& [propDef, values] : props)
    Logger::info("  {} ({}d) = [{}]", propDef.name, values.size(), formatValues(values));
}

// A property's values as text, or why the host would not give them.
static std::string propText(OfxPropertySetHandle set, const char* name) {
  const PropDef* def = find_prop_def(name);
  int dimension = 0;
  if (OfxStatus s = gPropSuite->propGetDimension(set, name, &dimension); s != kOfxStatOK)
    return std::string("unreadable, ") + ofxStatusToString(s);
  if (!def)
    return "not in the metadata";
  PropertyAccessor accessor(set, gPropSuite);
  std::vector<PropValue> values;
  if (dimension == 0 && def->dimension > 0)
    return readsDespiteDimension0(accessor, *def, values)
               ? formatValues(values) + " (with dimension 0)"
               : "empty";
  try {
    readProperty(accessor, *def, values);
  } catch (const std::exception& e) {
    return std::string("unreadable, ") + e.what();
  }
  return values.empty() ? "empty" : formatValues(values);
}

/**
 * Test property set compliance - verify all properties in a property set are accessible
 * Returns number of failures
 *
 * Can test either:
 * 1. Regular property sets: testPropertySetCompliance(accessor, "EffectDescriptor")
 * 2. Action arguments: testPropertySetCompliance(accessor, kOfxActionRender, "inArgs")
 */
int testPropertySetCompliance(PropertyAccessor& accessor, const char* setName,
                              const char* argType = nullptr) {
  const bool isAction = argType != nullptr;
  const std::string testName =
      isAction ? std::string(setName) + "." + argType : std::string(setName);
  Logger::info("========================================");
  Logger::info("Testing {} compliance: {}", isAction ? "action argument" : "property set",
               testName);
  Logger::info("========================================");

  const PropList* props = nullptr;
  if (isAction) {
    const auto it = action_props.find({setName, argType});
    props = it == action_props.end() ? nullptr : &it->second;
  } else {
    const auto it = prop_sets.find(setName);
    props = it == prop_sets.end() ? nullptr : &it->second;
  }
  if (!props) {
    Logger::error("'{}' is not in the metadata", testName);
    return 1;
  }

  // A host should return kOfxStatErrUnknown for a property that a set doesn't
  // have. A host that returns OK, with dimension 0, makes every missing property
  // look present, so such properties are counted as missing below.
  constexpr const char* kNoSuchProperty = "OfxTestPropNoSuchProperty";
  bool unknownLooksPresent = false;
  try {
    unknownLooksPresent = accessor.exists(kNoSuchProperty);
  } catch (const std::exception& e) {
    Logger::warn(
        "  ✗ for a property no set has, the host returns another status than "
        "kOfxStatErrUnknown: {}",
        e.what());
  }
  bool unknownReads = false;  // if so, reading a value proves nothing either
  if (unknownLooksPresent) {
    try {
      accessor.getRaw<int>(kNoSuchProperty, 0);
      unknownReads = true;
    } catch (const std::exception&) {  // NOLINT(bugprone-empty-catch): expected
    }
    Logger::warn(
        "  ✗ the host returns OK for a property no set has, so a missing property "
        "looks present with dimension 0{}",
        unknownReads ? ", and even reads" : "");
  }

  // Test each property
  int totalProps = 0;
  int accessibleProps = 0;
  int requiredMissing = 0;
  int optionalMissing = 0;
  int typeErrors = 0;
  int dimensionErrors = 0;

  for (const Prop& prop : *props) {
    totalProps++;
    const char* propName = prop.def.name;
    const PropDef* propDef = &prop.def;
    const bool isOptional = prop.host_optional;

    try {
      bool exists = accessor.exists(propName);
      if (!exists)
        throw openfx::PropertyNotFoundException(kOfxStatErrUnknown, propName);

      const int dimension = accessor.getDimensionRaw(propName);

      // A property of fixed dimension (0 in its definition means variable)
      // must hold that many values. With a host that returns OK for unknown
      // properties, a property with no values at all is missing.
      if (std::vector<PropValue> values;
          propDef->dimension != 0 && dimension == 0 && !unknownReads &&
          readsDespiteDimension0(accessor, *propDef, values)) {
        dimensionErrors++;
        Logger::warn("  ✗ {} - dimension 0, though its {} value(s) read", propName,
                     propDef->dimension);
        continue;
      }
      if (propDef->dimension != 0 && dimension == 0) {
        if (!unknownLooksPresent) {
          dimensionErrors++;
          Logger::warn("  ✗ {} - present but empty: dimension 0, expected {}", propName,
                       propDef->dimension);
        } else if (isOptional) {
          optionalMissing++;
        } else {
          requiredMissing++;
          Logger::warn("  ✗ {} - NOT ACCESSIBLE (required!): OK with dimension 0",
                       propName);
        }
        continue;
      }
      if (propDef->dimension != 0 && dimension != propDef->dimension) {
        dimensionErrors++;
        Logger::warn("  ✗ {} - dimension mismatch: expected {}, got {}", propName,
                     propDef->dimension, dimension);
      }

      // Try to read the property based on its type
      std::vector<PropValue> values;
      try {
        readProperty(accessor, *propDef, values);
        accessibleProps++;

        // For optional properties that are present, log them
        if (isOptional) {
          Logger::info("  ✓ {} - accessible (optional, dimension={})", propName,
                       dimension);
        }
      } catch (const std::exception& e) {
        typeErrors++;
        Logger::error("  ✗ {} - type error: {}", propName, e.what());
      }

    } catch (...) {
      // Property not accessible
      if (isOptional) {
        optionalMissing++;
        // Silently skip optional missing properties
      } else {
        requiredMissing++;
        Logger::warn("  ✗ {} - NOT ACCESSIBLE (required!)", propName);
      }
    }
  }

  // Summary
  Logger::info("----------------------------------------");
  Logger::info("'{}' compliance results:", testName);
  Logger::info("  Total properties defined: {}", totalProps);
  Logger::info("  Accessible: {}", accessibleProps);
  Logger::info("  Required missing: {}", requiredMissing);
  Logger::info("  Optional missing: {}", optionalMissing);
  Logger::info("  Dimension errors: {}", dimensionErrors);
  Logger::info("  Type errors: {}", typeErrors);

  const int failures = requiredMissing + dimensionErrors + typeErrors;
  if (failures == 0) {
    Logger::info("  ✓ COMPLIANCE TEST PASSED");
  } else {
    Logger::error("  ✗ COMPLIANCE TEST FAILED ({} issues)", failures);
  }
  Logger::info("========================================");

  return failures;
}

// ========================================================================
// Host support: features on which hosts differ, which a plugin has to check
// for rather than assume. Each finding is one log line starting "host
// support:", so a log from any host answers these questions without anyone
// reading this code.
// ========================================================================

// A Double2D parameter of each type that can hold a position or a size, each
// with a default of 0.5,0.5, in normalised coordinates if the host can declare
// that.
struct SpatialProbe {
  const char* name;
  const char* type;
  bool absolute;    // a position, not a size
  bool normalised;  // a type from ofxOld.h, read and written as fractions of the project
};
static constexpr SpatialProbe kSpatialProbes[] = {
    {"xy", kOfxParamDoubleTypeXY, false, false},
    {"xyAbsolute", kOfxParamDoubleTypeXYAbsolute, true, false},
    {"normalisedXY", kOfxParamDoubleTypeNormalisedXY, false, true},
    {"normalisedXYAbsolute", kOfxParamDoubleTypeNormalisedXYAbsolute, true, true},
};

// Whether the host implements the API at version major.minor or later. A host
// that doesn't give kOfxPropAPIVersion implements 1.0.
static bool hostImplementsApi(int major, int minor) {
  const std::vector<int> version = PropertyAccessor(gHost->host, gPropSuite)
                                       .soft()
                                       .getAll<PropId::OfxPropAPIVersion>();
  const int hostMajor = version.empty() ? 1 : version[0];
  const int hostMinor = version.size() < 2 ? 0 : version[1];
  return std::pair(hostMajor, hostMinor) >= std::pair(major, minor);
}

// Runs one check, so that an exception ends only that check and the checks
// after it still run.
template <typename Check>
static void runCheck(std::string_view what, Check&& check) {
  try {
    check();
  } catch (const std::exception& e) {
    Logger::error("host support: the check of {} stopped: {}", what, e.what());
  }
}

// Defines the probe parameters, and a StrChoice parameter if the host says it
// supports them, and reports which of them the host accepts.
static void reportParamSupport(OfxParamSetHandle paramSet) {
  const PropertyAccessor host(gHost->host, gPropSuite);
  runCheck("the host's identity", [&] {
    const std::string name(host.soft().get<PropId::OfxPropName>());
    const std::string version(host.soft().get<PropId::OfxPropVersionLabel>());
    const std::string style(
        host.soft().get<PropId::OfxImageEffectPropColourManagementStyle>());
    Logger::info("host support: {} {}, color management style \"{}\"", name, version,
                 style);
  });

  bool normalisedDefaults = false;
  for (const auto& probe : kSpatialProbes) {
    OfxPropertySetHandle props;
    if (OfxStatus s =
            gParamSuite->paramDefine(paramSet, kOfxParamTypeDouble2D, probe.name, &props);
        s != kOfxStatOK) {
      Logger::info("host support: defining a Double2D parameter failed: {}",
                   ofxStatusToString(s));
      break;
    }
    runCheck(probe.type, [&] {
      PropertyAccessor param(props, gPropSuite);
      const OfxStatus s =
          gPropSuite->propSetString(props, kOfxParamPropDoubleType, 0, probe.type);
      const std::string type(param.soft().get<PropId::OfxParamPropDoubleType>());
      if (&probe == kSpatialProbes) {
        normalisedDefaults = param.exists<PropId::OfxParamPropDefaultCoordinateSystem>();
        Logger::info(
            "host support: parameter descriptors have "
            "kOfxParamPropDefaultCoordinateSystem: {}",
            normalisedDefaults ? "yes"
                               : "no, so a spatial default is in canonical coordinates");
      }
      Logger::info("host support: Double2D kOfxParamPropDoubleType {}{}: {}", probe.type,
                   probe.normalised ? " (deprecated)" : "",
                   s != kOfxStatOK      ? std::string("refused, ") + ofxStatusToString(s)
                   : type == probe.type ? std::string("accepted")
                                        : "set, but reads back as \"" + type + "\"");
      if (normalisedDefaults && !probe.normalised)
        param.set<PropId::OfxParamPropDefaultCoordinateSystem>(
            kOfxParamCoordinatesNormalised);
      param.set<PropId::OfxParamPropDefault, double>(0.5, 0)
          .set<PropId::OfxParamPropDefault, double>(0.5, 1);
    });
  }

  // A host may accept the definition of a StrChoice parameter that it doesn't
  // support, and then fail to create the instance, so one is defined only if
  // the host says it supports them.
  runCheck("StrChoice parameters", [&] {
    const auto advertised = host.find<PropId::OfxParamHostPropSupportsStrChoice>();
    if (!advertised || !*advertised) {
      Logger::info(
          "host support: StrChoice parameters: "
          "kOfxParamHostPropSupportsStrChoice {}, so none is defined",
          advertised ? "0" : "missing");
      return;
    }
    OfxPropertySetHandle props;
    const OfxStatus s =
        gParamSuite->paramDefine(paramSet, kOfxParamTypeStrChoice, "strChoice", &props);
    if (s == kOfxStatOK)
      PropertyAccessor(props, gPropSuite)
          .soft()
          .setAll<PropId::OfxParamPropChoiceOption>({"First", "Second"})
          .setAll<PropId::OfxParamPropChoiceEnum>({"first", "second"})
          .set<PropId::OfxParamPropDefault, const char*>("first");
    Logger::info(
        "host support: StrChoice parameters: kOfxParamHostPropSupportsStrChoice {}; "
        "defining one: {}",
        advertised ? (*advertised ? "1" : "0") : "missing",
        s == kOfxStatOK ? "accepted" : ofxStatusToString(s));
  });
}

// Reports the project, and the value each probe parameter starts with: whether
// the parameter's default landed at the project's middle in canonical
// coordinates, or came back as fractions of the project.
static void reportSpatialDefaults(OfxImageEffectHandle instance) {
  auto nearly = [](OfxPointD a, OfxPointD b) {
    return std::fabs(a.x - b.x) <= 1e-6 * std::max(1.0, std::fabs(b.x)) &&
           std::fabs(a.y - b.y) <= 1e-6 * std::max(1.0, std::fabs(b.y));
  };
  std::optional<OfxPointD> size, offset;
  runCheck("the project", [&] {
    const PropertyAccessor effect(instance, gEffectSuite, gPropSuite);
    size = effect.getPointD<PropId::OfxImageEffectPropProjectSize>();
    offset = effect.getPointD<PropId::OfxImageEffectPropProjectOffset>();
    Logger::info("host support: project size {}x{}, offset {},{}", size->x, size->y,
                 offset->x, offset->y);
  });
  if (!offset || !gParamSuite)
    return;

  OfxParamSetHandle paramSet;
  gEffectSuite->getParamSet(instance, &paramSet);
  for (const auto& probe : kSpatialProbes) {
    OfxParamHandle param;
    OfxPropertySetHandle props;
    if (gParamSuite->paramGetHandle(paramSet, probe.name, &param, &props) != kOfxStatOK)
      continue;
    runCheck(std::string(probe.name) + "'s default", [&] {
      const PropertyAccessor paramProps = PropertyAccessor(props, gPropSuite).soft();
      const std::string type(paramProps.get<PropId::OfxParamPropDoubleType>());
      const std::string defaultIn(
          paramProps.get<PropId::OfxParamPropDefaultCoordinateSystem>());
      OfxPointD value{};
      gParamSuite->paramGetValue(param, &value.x, &value.y);

      const OfxPointD half{size->x / 2, size->y / 2};
      const OfxPointD target =
          probe.absolute ? OfxPointD{offset->x + half.x, offset->y + half.y} : half;
      const std::string targetName =
          probe.absolute ? "the project's middle" : "half the project's size";
      const std::string meaning =
          nearly(value, target)        ? targetName + ", in canonical coordinates"
          : !nearly(value, {0.5, 0.5}) ? "neither " + targetName + " nor 0.5,0.5"
          : probe.normalised           ? "fractions of the project"
                                       : "0.5,0.5 as given, in canonical coordinates";
      Logger::info("host support: {} ({}, default 0.5,0.5{}) starts at {},{}: {}",
                   probe.name, type,
                   probe.normalised    ? ""
                   : defaultIn.empty() ? " with no default coordinate system"
                                       : " in " + defaultIn,
                   value.x, value.y, meaning);
    });
  }
}

// Reports which of the optional suites (those a plugin may do without) the host
// has.
static void reportSuites() {
  struct Suite {
    const char* name;
    int version;
  };
  static constexpr Suite kOptional[] = {
      {kOfxMemorySuite, 1},
      {kOfxMultiThreadSuite, 1},
      {kOfxMessageSuite, 1},
      {kOfxMessageSuite, 2},
      {kOfxInteractSuite, 1},
      {kOfxProgressSuite, 1},
      {kOfxProgressSuite, 2},
      {kOfxTimeLineSuite, 1},
      {kOfxParametricParameterSuite, 1},
      {kOfxOpenGLRenderSuite, 1},
      {kOfxDrawSuite, 1},
  };
  std::string has, lacks;
  for (const auto& suite : kOptional) {
    std::string& list =
        gHost->fetchSuite(gHost->host, suite.name, suite.version) ? has : lacks;
    list += (list.empty() ? "" : ", ") + std::string(suite.name) + " V" +
            std::to_string(suite.version);
  }
  Logger::info("host support: suites: has {}; lacks {}", has.empty() ? "none" : has,
               lacks.empty() ? "none" : lacks);
}

// The checks each instance has had, so that each check runs once per instance.
// A host may run the plugin in several contexts in one process, each context
// with its own instances.
static std::mutex gChecksMutex;
static std::set<std::pair<OfxImageEffectHandle, std::string>> gChecksDone;

// Whether this is the instance's first time for this check.
static bool firstFor(OfxImageEffectHandle instance, const std::string& check) {
  std::lock_guard lock(gChecksMutex);
  return gChecksDone.emplace(instance, check).second;
}

// The thread on which the host created the instance, to compare other threads
// with.
static std::atomic<std::thread::id> gCreateThread;

static const char* whichThread() {
  return std::this_thread::get_id() == gCreateThread.load()
             ? "the thread that created the instance"
             : "another thread than the one that created the instance";
}

// Reports, once for each reason, whether InstanceChanged came on the thread
// that created the instance. A host may call InstanceChanged from another
// thread, in the middle of its own work, where calling back into the host can
// deadlock.
static void reportInstanceChangedThread(OfxImageEffectHandle instance,
                                        const std::string& reason) {
  if (!firstFor(instance, "InstanceChanged " + reason))
    return;
  Logger::info("host support: InstanceChanged ({}) runs on {}", reason, whichThread());
}

// Reports, from an instance's first render, what the host gives for the clips
// and the images: their properties, each region of definition in canonical
// coordinates and in pixels (x' = x * scale / PAR, y' = y * scale), which way
// rows run in memory, and any GPU API that the host enabled for this CPU plugin.
static void reportFirstRender(OfxImageEffectHandle instance,
                              OfxPropertySetHandle inArgs) {
  if (!firstFor(instance, "render"))
    return;
  runCheck("the first render", [&] {
    OfxTime time = 0;
    OfxPointD scale{1, 1};
    gPropSuite->propGetDouble(inArgs, kOfxPropTime, 0, &time);
    gPropSuite->propGetDoubleN(inArgs, kOfxImageEffectPropRenderScale, 2, &scale.x);
    std::string enabled;
    for (const char* api :
         {kOfxImageEffectPropOpenGLEnabled, kOfxImageEffectPropCudaEnabled,
          kOfxImageEffectPropMetalEnabled, kOfxImageEffectPropOpenCLEnabled}) {
      int on = 0;
      if (gPropSuite->propGetInt(inArgs, api, 0, &on) == kOfxStatOK && on)
        enabled += (enabled.empty() ? "" : ", ") + std::string(api);
    }
    OfxPropertySetHandle effectProps;
    gEffectSuite->getPropertySet(instance, &effectProps);
    Logger::info(
        "host support: the first render, at {} and render scale {},{}, on {}; project "
        "pixel aspect ratio {}",
        time, scale.x, scale.y, whichThread(),
        propText(effectProps, kOfxImageEffectPropProjectPixelAspectRatio));
    if (!enabled.empty())
      Logger::error(
          "host support: the render has {} enabled, which this plugin never asked for",
          enabled);

    for (const char* clipName :
         {kOfxImageEffectSimpleSourceClipName, kOfxImageEffectOutputClipName}) {
      OfxImageClipHandle clip;
      OfxPropertySetHandle clipProps;
      if (gEffectSuite->clipGetHandle(instance, clipName, &clip, &clipProps) !=
          kOfxStatOK)
        continue;
      std::string line;
      for (const char* name :
           {kOfxImageClipPropConnected, kOfxImageEffectPropPixelDepth,
            kOfxImageEffectPropComponents, kOfxImageEffectPropPreMultiplication,
            kOfxImagePropPixelAspectRatio, kOfxImageClipPropColourspace})
        line += std::string(line.empty() ? "" : "; ") + name + " " +
                propText(clipProps, name);
      Logger::info("host support: the {} clip: {}", clipName, line);

      OfxRectD canonical{};
      const OfxStatus rodStatus =
          gEffectSuite->clipGetRegionOfDefinition(clip, time, &canonical);
      OfxPropertySetHandle image = nullptr;
      if (gEffectSuite->clipGetImage(clip, time, nullptr, &image) != kOfxStatOK || !image)
        continue;
      OfxRectI bounds{}, pixels{};
      int rowBytes = 0;
      double aspect = 1;
      gPropSuite->propGetIntN(image, kOfxImagePropBounds, 4, &bounds.x1);
      gPropSuite->propGetIntN(image, kOfxImagePropRegionOfDefinition, 4, &pixels.x1);
      gPropSuite->propGetInt(image, kOfxImagePropRowBytes, 0, &rowBytes);
      gPropSuite->propGetDouble(image, kOfxImagePropPixelAspectRatio, 0, &aspect);
      gEffectSuite->clipReleaseImage(image);

      std::string regions;
      if (rodStatus != kOfxStatOK) {
        regions = std::string("the clip's region of definition is unreadable, ") +
                  ofxStatusToString(rodStatus);
      } else if (aspect <= 0) {
        regions = "the image's pixel aspect ratio is not positive";
      } else {
        const OfxRectD expected{canonical.x1 * scale.x / aspect, canonical.y1 * scale.y,
                                canonical.x2 * scale.x / aspect, canonical.y2 * scale.y};
        const bool matches = std::fabs(expected.x1 - pixels.x1) <= 1 &&
                             std::fabs(expected.y1 - pixels.y1) <= 1 &&
                             std::fabs(expected.x2 - pixels.x2) <= 1 &&
                             std::fabs(expected.y2 - pixels.y2) <= 1;
        regions = openfx::format(
            "the clip's region of definition {},{} to {},{} (canonical) is {},{} to "
            "{},{} "
            "in pixels, which {} the image's",
            canonical.x1, canonical.y1, canonical.x2, canonical.y2, expected.x1,
            expected.y1, expected.x2, expected.y2,
            matches ? "matches" : "does not match");
      }
      Logger::info(
          "host support: the {} image: bounds {},{} to {},{}, region of definition {},{} "
          "to {},{}, pixel aspect ratio {}, row bytes {} ({}); {}",
          clipName, bounds.x1, bounds.y1, bounds.x2, bounds.y2, pixels.x1, pixels.y1,
          pixels.x2, pixels.y2, aspect, rowBytes,
          rowBytes < 0 ? "rows run down in memory" : "rows run up in memory", regions);
    }
  });
}

// ========================================================================

////////////////////////////////////////////////////////////////////////////////
// how many times has actionLoad been called
static int gLoadCount = 0;

/** @brief Called at load */
static OfxStatus actionLoad(void) {
  Logger::info("loadAction()");
  if (gLoadCount != 0)
    Logger::error("Load action called more than once without unload being called");
  gLoadCount++;

  OfxStatus status = kOfxStatOK;

  try {
    // fetch the suites
    if (gHost == 0)
      Logger::error("Host pointer has not been set");
    if (!gHost)
      throw OfxException(kOfxStatErrBadHandle, "host");

    if (gLoadCount == 1) {
      Logger::info("loadAction - loading suites");
      // Every suite is fetched before any check, so the log lists every
      // suite that the host lacks.
      gEffectSuite = (OfxImageEffectSuiteV1*)fetchSuite(kOfxImageEffectSuite, 1, true);
      gPropSuite = (OfxPropertySuiteV1*)fetchSuite(kOfxPropertySuite, 1, true);
      gParamSuite = (OfxParameterSuiteV1*)fetchSuite(kOfxParameterSuite, 1, false);
      gMemorySuite = (OfxMemorySuiteV1*)fetchSuite(kOfxMemorySuite, 1, false);
      gThreadSuite = (OfxMultiThreadSuiteV1*)fetchSuite(kOfxMultiThreadSuite, 1, false);
      gMessageSuite = (OfxMessageSuiteV1*)fetchSuite(kOfxMessageSuite, 1, false);
      if (!gEffectSuite || !gPropSuite)
        throw OfxException(kOfxStatErrMissingHostFeature,
                           "TestProps needs the image effect and property suites");
      if (!gParamSuite)
        Logger::warn("Without the parameter suite, the parameter checks are skipped");

      Logger::info("loadAction - getting all props...");
      // Get all host props, property set name "ImageEffectHost"
      PropertyAccessor accessor = PropertyAccessor(gHost->host, gPropSuite);
      const auto prop_values = getAllPropertiesOfSet(accessor, "ImageEffectHost");
      Logger::info("loadAction - got {} props", prop_values.size());
      logPropValues("ImageEffectHost", prop_values);

      // Test host property set compliance
      Logger::info("loadAction - testing compliance...");
      testPropertySetCompliance(accessor, "ImageEffectHost");
      reportSuites();
    }
  }

  catch (const OfxException& e) {
    Logger::error("loadAction - {}", e.what());
    status = e.code();
  } catch (...) {
    Logger::error("loadAction - caught unknown err");
    status = kOfxStatErrFatal;
  }

  Logger::info("loadAction returning {}", status);
  return status;
}

/** @brief Called before unload */
static OfxStatus unLoadAction(void) {
  if (gLoadCount <= 0)
    Logger::error(
        "UnLoad action called without a corresponding load action having been called");
  gLoadCount--;

  // force these to null
  gEffectSuite = 0;
  gPropSuite = 0;
  gParamSuite = 0;
  gMemorySuite = 0;
  gThreadSuite = 0;
  gMessageSuite = 0;
  return kOfxStatOK;
}

//  instance construction
static OfxStatus createInstance(OfxImageEffectHandle effect) {
  gCreateThread.store(std::this_thread::get_id());
  reportSpatialDefaults(effect);
  return kOfxStatOK;
}

// instance destruction
static OfxStatus destroyInstance(OfxImageEffectHandle effect) {
  std::lock_guard lock(gChecksMutex);
  std::erase_if(gChecksDone, [effect](const auto& done) { return done.first == effect; });
  return kOfxStatOK;
}

// Keep the clip preferences the host offers
static OfxStatus getClipPreferences(OfxImageEffectHandle /*effect*/,
                                    OfxPropertySetHandle /*inArgs*/,
                                    OfxPropertySetHandle /*outArgs*/) {
  return kOfxStatReplyDefault;
}

// are the settings of the effect performing an identity operation
static OfxStatus isIdentity(OfxImageEffectHandle /*effect*/,
                            OfxPropertySetHandle /*inArgs*/,
                            OfxPropertySetHandle /*outArgs*/) {
  // In this case do the default, which in this case is to render
  return kOfxStatReplyDefault;
}

static bool gTestParamAnimation = true;  // test-param-animation in the configuration

// Exercises the keyframe half of the parameter suite on the "scale" parameter,
// which animates. The test sets two keys, checks what the curve does between
// and around them, then deletes the keys and puts the earlier value back. The
// test runs from InstanceChanged, which is legal: paramSetValueAtTime may be
// called from that action.
//
// The host interpolates as it likes, so the derivative and the integral are
// checked against the host's own curve, sampled with paramGetValueAtTime,
// rather than against a straight line. Each problem is logged and the test
// carries on.
static void testParamAnimation(OfxImageEffectHandle effect) {
  int problems = 0;
  auto ok = [&](const char* call, OfxStatus s) {
    if (s == kOfxStatOK)
      return true;
    Logger::warn("animation: {} returned {}", call, ofxStatusToString(s));
    ++problems;
    return false;
  };
  auto expect = [&](const char* what, double got, double want, double tolerance) {
    if (std::fabs(got - want) <= tolerance)
      return;
    Logger::warn("animation: {} is {}, expected {}", what, got, want);
    ++problems;
  };
  constexpr double kExact = 1e-9;

  OfxParamSetHandle paramSet;
  OfxParamHandle param;
  gEffectSuite->getParamSet(effect, &paramSet);
  if (!ok("paramGetHandle(scale)",
          gParamSuite->paramGetHandle(paramSet, "scale", &param, nullptr)))
    return;
  double before = 0;
  ok("paramGetValue", gParamSuite->paramGetValue(param, &before));
  bool valueAtFailed = false;  // reported once, not for every sample
  auto valueAt = [&](OfxTime t) {
    double v = 0;
    const OfxStatus s = gParamSuite->paramGetValueAtTime(param, t, &v);
    if (s != kOfxStatOK && !valueAtFailed) {
      valueAtFailed = true;
      ok("paramGetValueAtTime", s);
    }
    return v;
  };

  const bool keyed = ok("paramSetValueAtTime at frame 0",
                        gParamSuite->paramSetValueAtTime(param, 0.0, 1.0)) &&
                     ok("paramSetValueAtTime at frame 10",
                        gParamSuite->paramSetValueAtTime(param, 10.0, 3.0));
  unsigned int keys = 0;
  if (keyed && ok("paramGetNumKeys", gParamSuite->paramGetNumKeys(param, &keys)))
    expect("the number of keys", keys, 2, kExact);
  // Without the two keys there is no curve to check, and a host may not cope
  // with questions about a curve that doesn't exist.
  if (keys != 2) {
    Logger::warn("animation: without the two keys set, the curve isn't checked");
  } else {
    OfxTime keyTime = 0;
    if (ok("paramGetKeyTime", gParamSuite->paramGetKeyTime(param, 1, &keyTime)))
      expect("the time of the second key", keyTime, 10, kExact);
    int index = -1;
    if (ok("paramGetKeyIndex before frame 5",
           gParamSuite->paramGetKeyIndex(param, 5.0, -1, &index)))
      expect("the key before frame 5", index, 0, kExact);
    if (ok("paramGetKeyIndex after frame 5",
           gParamSuite->paramGetKeyIndex(param, 5.0, 1, &index)))
      expect("the key after frame 5", index, 1, kExact);

    expect("the value at the first key", valueAt(0.0), 1.0, kExact);
    expect("the value at the second key", valueAt(10.0), 3.0, kExact);
    expect("the value before the first key", valueAt(-5.0), 1.0, kExact);
    const double middle = valueAt(5.0);
    Logger::info("host support: halfway between keys of 1 and 3 the value is {}", middle);
    if (middle < 1.0 || middle > 3.0) {
      Logger::warn("animation: the value halfway between keys of 1 and 3 is {}", middle);
      ++problems;
    }

    // The slope at frame 5 by central difference, and the area under the
    // curve from frame 0 to 10 by the trapezoid rule; both are close to exact
    // for any smooth interpolation.
    const double slope = valueAt(5.5) - valueAt(4.5);
    double derivative = 0;
    if (ok("paramGetDerivative",
           gParamSuite->paramGetDerivative(param, 5.0, &derivative)))
      expect("the derivative at frame 5", derivative, slope,
             0.01 + 0.02 * std::fabs(slope));
    constexpr int kSteps = 40;
    double area = 0;
    for (int i = 0; i < kSteps; ++i)
      area += (valueAt(i * 10.0 / kSteps) + valueAt((i + 1) * 10.0 / kSteps)) / 2 *
              (10.0 / kSteps);
    double integral = 0;
    if (ok("paramGetIntegral",
           gParamSuite->paramGetIntegral(param, 0.0, 10.0, &integral)))
      expect("the integral from frame 0 to 10", integral, area, 0.01 * std::fabs(area));

    // Whether setting the value of a parameter with keys adds a key or moves
    // one varies between hosts; the specification leaves it open.
    unsigned int keysBefore = 0;
    gParamSuite->paramGetNumKeys(param, &keysBefore);
    unsigned int keysAfter = keysBefore;
    if (ok("paramSetValue on a parameter with keys",
           gParamSuite->paramSetValue(param, 2.5))) {
      gParamSuite->paramGetNumKeys(param, &keysAfter);
      double now = 0;
      gParamSuite->paramGetValue(param, &now);
      Logger::info(
          "host support: paramSetValue(2.5) on a parameter with {} keys leaves {} keys "
          "and the current value {}",
          keysBefore, keysAfter, now);
    }

    if (ok("paramDeleteKey", gParamSuite->paramDeleteKey(param, 10.0)) &&
        ok("paramGetNumKeys", gParamSuite->paramGetNumKeys(param, &keys)))
      expect("the number of keys after deleting one", keys, keysAfter - 1.0, kExact);
  }
  if (keys > 0 && ok("paramDeleteAllKeys", gParamSuite->paramDeleteAllKeys(param))) {
    if (ok("paramGetNumKeys", gParamSuite->paramGetNumKeys(param, &keys)))
      expect("the number of keys after deleting them all", keys, 0, kExact);
    double after = 0;
    gParamSuite->paramGetValue(param, &after);
    Logger::info(
        "host support: with every key deleted the value is {}; before the keys it was {}",
        after, before);
  }
  ok("paramSetValue", gParamSuite->paramSetValue(param, before));

  if (problems)
    Logger::warn("animation: {} problem(s) with the keyframe calls", problems);
  else
    Logger::info("animation: the keyframe calls behaved as expected");
}

// Exercises string and bytes values in both directions, on the "caption" and
// "data" parameters. The test sets a value that the host must copy, reads that
// value back, then puts the parameter's own value back. Each value read is
// copied at once, as the strictest lifetime proposed in OpenFX issue #273
// requires. Whether the host kept its own copy for as long as the audited rule
// says is for the string audit to check, when the audit is on.
static void testStringParams(OfxImageEffectHandle effect) {
  OfxParamSetHandle paramSet;
  OfxParamHandle caption, data;
  gEffectSuite->getParamSet(effect, &paramSet);

  if (gParamSuite->paramGetHandle(paramSet, "caption", &caption, nullptr) == kOfxStatOK) {
    char* got = nullptr;
    gParamSuite->paramGetValue(caption, &got);
    const std::string original = got ? got : "";
    const std::string text = "set by the plugin";
    gParamSuite->paramSetValue(caption, text.c_str());
    gParamSuite->paramGetValue(caption, &got);
    const std::string now = got ? got : "";
    gParamSuite->paramGetValueAtTime(caption, 5.0, &got);
    const std::string later = got ? got : "";
    if (now != text || later != text)
      Logger::error("strings: caption reads \"{}\" now and \"{}\" at frame 5, not \"{}\"",
                    now, later, text);
    gParamSuite->paramSetValue(caption, original.c_str());
  } else {
    Logger::warn("strings: no caption parameter to test");
  }

  if (gParamSuite->paramGetHandle(paramSet, "data", &data, nullptr) == kOfxStatOK) {
    OfxBytes was{};
    gParamSuite->paramGetValue(data, &was);
    const std::string original =
        was.data ? std::string(reinterpret_cast<const char*>(was.data), was.length) : "";
    const std::string bytes("O\0F\0X", 5);
    const OfxBytes in{reinterpret_cast<const unsigned char*>(bytes.data()), bytes.size()};
    gParamSuite->paramSetValue(data, &in);
    OfxBytes out{};
    gParamSuite->paramGetValue(data, &out);
    const std::string read =
        out.data ? std::string(reinterpret_cast<const char*>(out.data), out.length) : "";
    if (read != bytes)
      Logger::error("strings: data reads {} bytes, not the {} the plugin set",
                    read.size(), bytes.size());
    const OfxBytes restore{reinterpret_cast<const unsigned char*>(original.data()),
                           original.size()};
    gParamSuite->paramSetValue(data, &restore);
  } else {
    Logger::warn("strings: no data parameter to test");
  }
}

// Reads the caption parameter's value at a time, copying it at once, and then
// reads the current value only for the string audit. The audit sees the string
// parameter values the host returns in every action that calls this function,
// on whichever thread the action runs, and checks that the second read leaves
// the first string intact.
static std::string readCaption(OfxImageEffectHandle effect, OfxTime time) {
  if (!gParamSuite)
    return {};
  OfxParamSetHandle paramSet;
  OfxParamHandle caption;
  gEffectSuite->getParamSet(effect, &paramSet);
  if (gParamSuite->paramGetHandle(paramSet, "caption", &caption, nullptr) != kOfxStatOK)
    return {};
  char* value = nullptr;
  gParamSuite->paramGetValueAtTime(caption, time, &value);
  const std::string atTime = value ? value : "";
  gParamSuite->paramGetValue(caption, &value);
  return atTime;
}

////////////////////////////////////////////////////////////////////////////////
// function called when the instance has been changed by anything
static OfxStatus instanceChanged(OfxImageEffectHandle instance,
                                 OfxPropertySetHandle inArgs,
                                 OfxPropertySetHandle /*outArgs*/) {
  // Test property set compliance (the action has no outArgs)
  PropertyAccessor in_accessor = PropertyAccessor(inArgs, gPropSuite);
  testPropertySetCompliance(in_accessor, kOfxActionInstanceChanged, "inArgs");

  auto accessor = PropertyAccessor(instance, gEffectSuite, gPropSuite);
  testPropertySetCompliance(accessor, "EffectInstance");

  if (gParamSuite && firstFor(instance, "parameters")) {
    if (gTestParamAnimation)
      testParamAnimation(instance);
    testStringParams(instance);
  }

  char* reason = nullptr;
  gPropSuite->propGetString(inArgs, kOfxPropChangeReason, 0, &reason);
  reportInstanceChangedThread(instance, reason ? reason : "no reason given");

  char* changed = nullptr;
  gPropSuite->propGetString(inArgs, kOfxPropName, 0, &changed);
  if (changed && std::string_view(changed) == "caption") {
    OfxTime time = 0;
    gPropSuite->propGetDouble(inArgs, kOfxPropTime, 0, &time);
    Logger::info("strings: caption changed to \"{}\"", readCaption(instance, time));
  }

  // don't trap any others
  return kOfxStatReplyDefault;
}

// the process code  that the host sees
// The parts of an image that the copy below needs, read from the image's
// property set.
struct ImageView {
  char* data = nullptr;
  OfxRectI bounds{};
  int rowBytes = 0;
  int pixelBytes = 0;

  explicit ImageView(OfxPropertySetHandle image) {
    if (!image)
      return;
    void* ptr = nullptr;
    gPropSuite->propGetPointer(image, kOfxImagePropData, 0, &ptr);
    data = static_cast<char*>(ptr);
    gPropSuite->propGetIntN(image, kOfxImagePropBounds, 4, &bounds.x1);
    gPropSuite->propGetInt(image, kOfxImagePropRowBytes, 0, &rowBytes);
    char* value = nullptr;
    gPropSuite->propGetString(image, kOfxImageEffectPropPixelDepth, 0, &value);
    const std::string depth = value ? value : "";
    gPropSuite->propGetString(image, kOfxImageEffectPropComponents, 0, &value);
    const std::string components = value ? value : "";
    const int channels = components == kOfxImageComponentRGBA  ? 4
                         : components == kOfxImageComponentRGB ? 3
                                                               : 1;
    const int depthBytes = depth == kOfxBitDepthFloat  ? 4
                           : depth == kOfxBitDepthByte ? 1
                                                       : 2;
    pixelBytes = channels * depthBytes;
  }
  char* pixel(int x, int y) const {
    return data + static_cast<ptrdiff_t>(y - bounds.y1) * rowBytes +
           static_cast<ptrdiff_t>(x - bounds.x1) * pixelBytes;
  }
};

// Copies the source to the output over the render window, so the effect
// passes its input through; transparent black where there is no source.
static OfxStatus copySource(OfxImageEffectHandle instance, OfxPropertySetHandle inArgs) {
  OfxTime time = 0;
  OfxRectI window{};
  gPropSuite->propGetDouble(inArgs, kOfxPropTime, 0, &time);
  gPropSuite->propGetIntN(inArgs, kOfxImageEffectPropRenderWindow, 4, &window.x1);
  OfxImageClipHandle srcClip = nullptr, dstClip = nullptr;
  gEffectSuite->clipGetHandle(instance, kOfxImageEffectSimpleSourceClipName, &srcClip,
                              nullptr);
  gEffectSuite->clipGetHandle(instance, kOfxImageEffectOutputClipName, &dstClip, nullptr);
  OfxPropertySetHandle srcImage = nullptr, dstImage = nullptr;
  if (gEffectSuite->clipGetImage(dstClip, time, nullptr, &dstImage) != kOfxStatOK)
    return kOfxStatFailed;
  if (srcClip)
    gEffectSuite->clipGetImage(srcClip, time, nullptr, &srcImage);
  const ImageView dst(dstImage), src(srcImage);
  const bool copy = src.data && src.pixelBytes == dst.pixelBytes;
  const int x1 = std::max(window.x1, dst.bounds.x1),
            x2 = std::min(window.x2, dst.bounds.x2);
  const int y1 = std::max(window.y1, dst.bounds.y1),
            y2 = std::min(window.y2, dst.bounds.y2);
  for (int y = y1; y < y2 && x1 < x2; ++y) {
    std::memset(dst.pixel(x1, y), 0, static_cast<size_t>(x2 - x1) * dst.pixelBytes);
    if (!copy || y < src.bounds.y1 || y >= src.bounds.y2)
      continue;
    const int cx1 = std::max(x1, src.bounds.x1), cx2 = std::min(x2, src.bounds.x2);
    if (cx1 < cx2)
      std::memcpy(dst.pixel(cx1, y), src.pixel(cx1, y),
                  static_cast<size_t>(cx2 - cx1) * dst.pixelBytes);
  }
  if (srcImage)
    gEffectSuite->clipReleaseImage(srcImage);
  gEffectSuite->clipReleaseImage(dstImage);
  return kOfxStatOK;
}

static OfxStatus render(OfxImageEffectHandle instance, OfxPropertySetHandle inArgs,
                        OfxPropertySetHandle /*outArgs*/) {
  // Test property set compliance (the action has no outArgs)
  PropertyAccessor in_accessor = PropertyAccessor(inArgs, gPropSuite);
  testPropertySetCompliance(in_accessor, kOfxImageEffectActionRender, "inArgs");

  auto accessor = PropertyAccessor(instance, gEffectSuite, gPropSuite);
  testPropertySetCompliance(accessor, "EffectInstance");

  reportFirstRender(instance, inArgs);
  OfxTime time = 0;
  gPropSuite->propGetDouble(inArgs, kOfxPropTime, 0, &time);
  Logger::debug("strings: caption at {} is \"{}\"", time, readCaption(instance, time));
  return copySource(instance, inArgs);
}

static OfxStatus getRegionOfDefinition(OfxImageEffectHandle instance,
                                       OfxPropertySetHandle inArgs,
                                       OfxPropertySetHandle outArgs) {
  // Test property set compliance
  PropertyAccessor in_accessor = PropertyAccessor(inArgs, gPropSuite);
  testPropertySetCompliance(in_accessor, kOfxImageEffectActionGetRegionOfDefinition,
                            "inArgs");
  PropertyAccessor out_accessor = PropertyAccessor(outArgs, gPropSuite);
  testPropertySetCompliance(out_accessor, kOfxImageEffectActionGetRegionOfDefinition,
                            "outArgs");

  auto accessor = PropertyAccessor(instance, gEffectSuite, gPropSuite);
  testPropertySetCompliance(accessor, "EffectInstance");

  return kOfxStatReplyDefault;
}

static OfxStatus getRegionsOfInterest(OfxImageEffectHandle instance,
                                      OfxPropertySetHandle inArgs,
                                      OfxPropertySetHandle /*outArgs*/) {
  // Test property set compliance
  PropertyAccessor in_accessor = PropertyAccessor(inArgs, gPropSuite);
  testPropertySetCompliance(in_accessor, kOfxImageEffectActionGetRegionsOfInterest,
                            "inArgs");
  // The outArgs hold a region per input clip for the plugin to set, so they
  // contain nothing from the host to check.

  auto accessor = PropertyAccessor(instance, gEffectSuite, gPropSuite);
  testPropertySetCompliance(accessor, "EffectInstance");

  return kOfxStatReplyDefault;
}

// The specification lets a host call GetTimeDomain only on an instance in the
// general context; in every other context the host controls the frame range.
// A call in another context is logged, and the host keeps its own range.
static OfxStatus getTimeDomain(OfxImageEffectHandle instance) {
  OfxPropertySetHandle effectProps;
  gEffectSuite->getPropertySet(instance, &effectProps);
  char* context = nullptr;
  if (gPropSuite->propGetString(effectProps, kOfxImageEffectPropContext, 0, &context) ==
          kOfxStatOK &&
      context && strcmp(context, kOfxImageEffectContextGeneral) != 0)
    Logger::error(
        "host support: {} called in the {} context, but a host may call it "
        "only in the general context",
        kOfxImageEffectActionGetTimeDomain, context);
  return kOfxStatReplyDefault;
}

// Defines the parameters that the parameter checks use.
static void defineParams(OfxImageEffectHandle effect) {
  OfxParamSetHandle paramSet;
  gEffectSuite->getParamSet(effect, &paramSet);

  // simple param test
  OfxPropertySetHandle props;
  gParamSuite->paramDefine(paramSet, kOfxParamTypeDouble, "scale", &props);
  PropertyAccessor accessor(props, gPropSuite);
  // Traditional API - note explicit type for multi-type property
  accessor.set<PropId::OfxParamPropDefault, double>(0)
      .set<PropId::OfxParamPropHint>("Enables scales on individual components")
      .set<PropId::OfxParamPropScriptName>("scale")
      .set<PropId::OfxPropLabel>("Scale Param");

  // The parameter type's accessor sets the properties whose type depends on
  // the parameter's type, such as the default, with that type: double here.
  plugin::propsets::ParamDouble paramDesc(accessor);
  paramDesc.setDefaultValue(1.0);  // the property's dimension varies, so index 0
  paramDesc.setMin(0.0, 0);        // the same, with the index given
  paramDesc.setMax(10.0, 0);
  Logger::info("  Using ParamDouble accessor with multi-type properties!");

  if (OfxStatus s =
          gParamSuite->paramDefine(paramSet, kOfxParamTypeString, "caption", &props);
      s == kOfxStatOK)
    PropertyAccessor(props, gPropSuite)
        .set<PropId::OfxParamPropDefault, const char*>("caption default")
        .set<PropId::OfxPropLabel>("Caption");
  else
    Logger::warn("the host refused a string parameter: {}", ofxStatusToString(s));
  // Bytes parameters are new in OFX 1.5. An older host may fail on a parameter
  // type it doesn't know rather than refuse it, so only a 1.5 host is asked.
  if (!hostImplementsApi(1, 5))
    Logger::info(
        "host support: the host implements an API before 1.5, so no bytes "
        "parameter is defined");
  else if (OfxStatus s =
               gParamSuite->paramDefine(paramSet, kOfxParamTypeBytes, "data", &props);
           s == kOfxStatOK)
    PropertyAccessor(props, gPropSuite).set<PropId::OfxPropLabel>("Data");
  else
    Logger::warn("the host refused a bytes parameter: {}", ofxStatusToString(s));
  reportParamSupport(paramSet);
}

//  describe the plugin in context
static OfxStatus describeInContext(OfxImageEffectHandle effect,
                                   OfxPropertySetHandle inArgs) {
  // Test property set compliance
  PropertyAccessor accessor = PropertyAccessor(inArgs, gPropSuite);
  testPropertySetCompliance(accessor, kOfxImageEffectActionDescribeInContext, "inArgs");
  accessor = PropertyAccessor(effect, gEffectSuite, gPropSuite);
  testPropertySetCompliance(accessor, "EffectDescriptor");

  OfxPropertySetHandle props;
  // define the output clip
  gEffectSuite->clipDefine(effect, kOfxImageEffectOutputClipName, &props);
  accessor = PropertyAccessor(props, gPropSuite);
  accessor.setAll<PropId::OfxImageEffectPropSupportedComponents>(
      {kOfxImageComponentRGBA, kOfxImageComponentAlpha});

  // define the single source clip. In the general context it is optional, so
  // that a host can be checked with no input connected; render then gives black.
  gEffectSuite->clipDefine(effect, kOfxImageEffectSimpleSourceClipName, &props);
  accessor = PropertyAccessor(props, gPropSuite);
  accessor.setAll<PropId::OfxImageEffectPropSupportedComponents>(
      {kOfxImageComponentRGBA, kOfxImageComponentAlpha});
  if (std::string_view(PropertyAccessor(inArgs, gPropSuite)
                           .get<PropId::OfxImageEffectPropContext>()) ==
      kOfxImageEffectContextGeneral)
    accessor.set<PropId::OfxImageClipPropOptional>(1);

  if (gParamSuite)
    defineParams(effect);

  // Log all the effect descriptor's props
  OfxPropertySetHandle effectProps;
  gEffectSuite->getPropertySet(effect, &effectProps);
  PropertyAccessor effect_accessor = PropertyAccessor(effectProps, gPropSuite);
  const auto prop_values = getAllPropertiesOfSet(effect_accessor, "EffectDescriptor");
  logPropValues("EffectDescriptor", prop_values);

  return kOfxStatOK;
}

////////////////////////////////////////////////////////////////////////////////
// code for the plugin's description routine

// contexts we support
static std::vector<const char*> supportedContexts{
    kOfxImageEffectContextGenerator,  kOfxImageEffectContextFilter,
    kOfxImageEffectContextTransition, kOfxImageEffectContextPaint,
    kOfxImageEffectContextGeneral,    kOfxImageEffectContextRetimer};

// pixel depths we support
static std::vector<const char*> supportedPixelDepths{kOfxBitDepthByte, kOfxBitDepthShort,
                                                     kOfxBitDepthFloat};

static OfxStatus actionDescribe(OfxImageEffectHandle effect) {
  // get the property handle for the plugin
  OfxPropertySetHandle effectProps;
  gEffectSuite->getPropertySet(effect, &effectProps);

  PropertyAccessor accessor = PropertyAccessor(effectProps, gPropSuite);
  // Test property set compliance
  testPropertySetCompliance(accessor, "EffectDescriptor");

  // Low-level PropertyAccessor API
  accessor.set<PropId::OfxPropLabel>("C++ Property Tester")
      .set<PropId::OfxImageEffectPluginPropGrouping>("OFX Example (C++)")
      .set<PropId::OfxImageEffectPropSupportsMultipleClipDepths>(false)
      .setAll<PropId::OfxImageEffectPropSupportedContexts>(supportedContexts)
      .setAll<PropId::OfxImageEffectPropSupportedPixelDepths>(supportedPixelDepths);
  // Properties a host may leave out; soft() skips any that the host doesn't have
  accessor.soft()
      .set<PropId::OfxPropVersionLabel>("1.0")
      .setAll<PropId::OfxPropVersion>({1, 0, 0})
      .set<PropId::OfxPropPluginDescription>(
          "Sample plugin which logs all actions and properties");

  // OR: high-level, simpler (still type-safe) property set accessor API
  Logger::info("Testing property set accessor classes...");
  plugin::propsets::EffectDescriptor effectDesc(accessor);

  // Simplified setters via property set class (same as above, but more convenient)
  // Also chainable for fluent interface!
  effectDesc.setLabel("C++ Property Tester")
      .setGrouping("OFX Example (C++)")
      .setSupportsMultipleClipDepths(false)
      .setSupportedContexts(supportedContexts)
      .setSupportedPixelDepths(supportedPixelDepths);
  // and again the properties a host may leave out
  effectDesc.soft().setVersionLabel("1.0").setVersion({1, 0, 0}).setPluginDescription(
      "Sample plugin, logging all actions & properties");

  // Test host-specific property extensibility (will fail at runtime but compiles!)
  Logger::info("Testing host-specific property extensibility...");
  try {
    // Test the myhost properties (from examples/host-specific-props), which
    // only MyHost has. find() tells a missing property apart from an empty one.
    const auto viewerProcess = accessor.find<myhost::PropId::MyHostViewerProcess>();
    Logger::info("  MyHost viewer process: {}",
                 viewerProcess ? viewerProcess->c_str() : "(not available)");

    const auto projectPath = accessor.find<myhost::PropId::MyHostProjectPath>();
    Logger::info("  MyHost project path: {}",
                 projectPath ? projectPath->c_str() : "(not available)");

    auto nodeColor = accessor.soft().getAll<myhost::PropId::MyHostNodeColor>();
    Logger::info("  MyHost node color dimension: {}", nodeColor.size());

    // Test setting host properties
    accessor.setAll<myhost::PropId::MyHostNodeColor>({255, 128, 64});

  } catch (const PropertyNotFoundException& e) {
    Logger::info(
        "  Host properties not available (expected) - but compilation succeeded!");
  } catch (...) {
    Logger::info("  Host properties failed (expected) - but compilation succeeded!");
  }

  Logger::info("host support: kOfxPluginPropFilePath in Describe: {}",
               propText(effectProps, kOfxPluginPropFilePath));

  // After setting up, log all known props
  const auto prop_values = getAllPropertiesOfSet(accessor, "EffectDescriptor");
  logPropValues("EffectDescriptor", prop_values);

  return kOfxStatOK;
}

////////////////////////////////////////////////////////////////////////////////.
// check handles to the main function
static void checkMainHandles(const char* action, const void* handle,
                             OfxPropertySetHandle inArgsHandle,
                             OfxPropertySetHandle outArgsHandle, bool handleCanBeNull,
                             bool inArgsCanBeNull, bool outArgsCanBeNull) {
  auto check = [&](const char* what, const void* h, bool canBeNull) {
    if (canBeNull) {
      if (h)
        Logger::warn("'{}' handle passed to '{}' is unexpectedly not null", what, action);
    } else if (!h) {
      Logger::error("'{}' handle passed to '{}' is null", what, action);
      throw OfxException(kOfxStatErrBadHandle,
                         std::string(what) + " handle for " + action);
    }
  };
  check("effect", handle, handleCanBeNull);
  check("inArgs", inArgsHandle, inArgsCanBeNull);
  check("outArgs", outArgsHandle, outArgsCanBeNull);
}

////////////////////////////////////////////////////////////////////////////////
// The main function
static OfxStatus pluginMain(const char* action, const void* handle,
                            OfxPropertySetHandle inArgsHandle,
                            OfxPropertySetHandle outArgsHandle) {
  Logger::info(">>> {}", action);
  OfxStatus stat = kOfxStatReplyDefault;

  try {
    // cast to handle appropriate type
    OfxImageEffectHandle effectHandle = (OfxImageEffectHandle)handle;

    // Load fails without these suites, but a host may send actions anyway.
    const bool loadOrUnload =
        !strcmp(action, kOfxActionLoad) || !strcmp(action, kOfxActionUnload);
    if (!loadOrUnload && (!gEffectSuite || !gPropSuite))
      throw OfxException(kOfxStatErrMissingHostFeature,
                         "TestProps needs the image effect and property suites");

    if (!strcmp(action, kOfxActionLoad)) {
      checkMainHandles(action, handle, inArgsHandle, outArgsHandle, true, true, true);
      stat = actionLoad();
    } else if (!strcmp(action, kOfxActionUnload)) {
      checkMainHandles(action, handle, inArgsHandle, outArgsHandle, true, true, true);
      stat = unLoadAction();
    } else if (!strcmp(action, kOfxActionDescribe)) {
      checkMainHandles(action, handle, inArgsHandle, outArgsHandle, false, true, true);
      stat = actionDescribe(effectHandle);
    } else if (!strcmp(action, kOfxActionPurgeCaches)) {
      checkMainHandles(action, handle, inArgsHandle, outArgsHandle, false, true, true);
    } else if (!strcmp(action, kOfxActionSyncPrivateData)) {
      checkMainHandles(action, handle, inArgsHandle, outArgsHandle, false, true, true);
    } else if (!strcmp(action, kOfxActionCreateInstance)) {
      checkMainHandles(action, handle, inArgsHandle, outArgsHandle, false, true, true);
      stat = createInstance(effectHandle);
    } else if (!strcmp(action, kOfxActionDestroyInstance)) {
      checkMainHandles(action, handle, inArgsHandle, outArgsHandle, false, true, true);
      stat = destroyInstance(effectHandle);
    } else if (!strcmp(action, kOfxActionInstanceChanged)) {
      checkMainHandles(action, handle, inArgsHandle, outArgsHandle, false, false, true);
      stat = instanceChanged(effectHandle, inArgsHandle, outArgsHandle);
    } else if (!strcmp(action, kOfxActionBeginInstanceChanged)) {
      checkMainHandles(action, handle, inArgsHandle, outArgsHandle, false, false, true);
    } else if (!strcmp(action, kOfxActionEndInstanceChanged)) {
      checkMainHandles(action, handle, inArgsHandle, outArgsHandle, false, false, true);
    } else if (!strcmp(action, kOfxActionBeginInstanceEdit)) {
      checkMainHandles(action, handle, inArgsHandle, outArgsHandle, false, true, true);
    } else if (!strcmp(action, kOfxActionEndInstanceEdit)) {
      checkMainHandles(action, handle, inArgsHandle, outArgsHandle, false, true, true);
    } else if (!strcmp(action, kOfxImageEffectActionGetRegionOfDefinition)) {
      checkMainHandles(action, handle, inArgsHandle, outArgsHandle, false, false, false);
      stat = getRegionOfDefinition(effectHandle, inArgsHandle, outArgsHandle);
    } else if (!strcmp(action, kOfxImageEffectActionGetRegionsOfInterest)) {
      checkMainHandles(action, handle, inArgsHandle, outArgsHandle, false, false, false);
      stat = getRegionsOfInterest(effectHandle, inArgsHandle, outArgsHandle);
    } else if (!strcmp(action, kOfxImageEffectActionGetTimeDomain)) {
      checkMainHandles(action, handle, inArgsHandle, outArgsHandle, false, true, false);
      stat = getTimeDomain(effectHandle);
    } else if (!strcmp(action, kOfxImageEffectActionGetFramesNeeded)) {
      checkMainHandles(action, handle, inArgsHandle, outArgsHandle, false, false, false);
    } else if (!strcmp(action, kOfxImageEffectActionGetClipPreferences)) {
      checkMainHandles(action, handle, inArgsHandle, outArgsHandle, false, true, false);
      stat = getClipPreferences(effectHandle, inArgsHandle, outArgsHandle);
    } else if (!strcmp(action, kOfxImageEffectActionIsIdentity)) {
      checkMainHandles(action, handle, inArgsHandle, outArgsHandle, false, false, false);
      stat = isIdentity(effectHandle, inArgsHandle, outArgsHandle);
    } else if (!strcmp(action, kOfxImageEffectActionRender)) {
      checkMainHandles(action, handle, inArgsHandle, outArgsHandle, false, false, true);
      stat = render(effectHandle, inArgsHandle, outArgsHandle);
    } else if (!strcmp(action, kOfxImageEffectActionBeginSequenceRender)) {
      checkMainHandles(action, handle, inArgsHandle, outArgsHandle, false, false, true);
    } else if (!strcmp(action, kOfxImageEffectActionEndSequenceRender)) {
      checkMainHandles(action, handle, inArgsHandle, outArgsHandle, false, false, true);
    } else if (!strcmp(action, kOfxImageEffectActionDescribeInContext)) {
      checkMainHandles(action, handle, inArgsHandle, outArgsHandle, false, false, true);
      stat = describeInContext(effectHandle, inArgsHandle);
    } else {
      Logger::error("Unknown action '{}'", action);
    }
  } catch (const std::bad_alloc&) {
    // catch memory
    Logger::error("OFX Plugin Memory error");
    stat = kOfxStatErrMemory;
  } catch (const OfxException& e) {
    // a status code thrown by this plugin or the bindings
    Logger::error("{}", e.what());
    stat = e.code();
  } catch (const std::exception& e) {
    // standard exceptions
    Logger::error("Plugin exception: '{}'", e.what());
    stat = kOfxStatErrUnknown;
  } catch (...) {
    // everything else
    Logger::error("Uncaught misc plugin exception");
    stat = kOfxStatErrUnknown;
  }

  Logger::info("<<< {} = {}", action, stat);

  // other actions to take the default value
  return stat;
}

// function to set the host structure
static void setHostFunc(OfxHost* hostStruct) {
  // Set the plugin name context for all logging
  Logger::setContext(kPluginName);

  Logger::info("setHostFunc()");
  if (hostStruct == 0)
    Logger::error("host is a null pointer");
  gHost = hostStruct;
}

////////////////////////////////////////////////////////////////////////////////
// the plugin struct
static OfxPlugin basicPlugin = {kOfxImageEffectPluginApi,
                                1,
                                "org.openeffects.cpp.propertyTester",
                                1,
                                0,
                                setHostFunc,
                                pluginMain};

// The plugin as the test configuration sets it up: with the host's string
// lifetimes audited, if the configuration asks for that.
static OfxPlugin* configured(OfxPlugin* plugin) {
  try {
    auto config = ofxtest::Config::fromEnvironment();
    if (!config)
      return plugin;
    config->warnUnknownKeys("plugin", {"log", "log-file", "string-audit",
                                       "string-audit-fail", "test-param-animation"});
    gTestParamAnimation =
        config->get<bool>("plugin", "test-param-animation").value_or(true);
    if (auto path = config->get<std::string>("plugin", "log-file")) {
      if (!Logger::logToFile(*path))
        throw std::runtime_error("cannot open log file " + *path);
      Logger::setContext(kPluginName);
    }
    if (auto level = config->logLevel("plugin"))
      Logger::setLevel(*level);
    if (auto name = config->get<std::string>("plugin", "string-audit")) {
      auto rule = ofxtest::stringRuleFromName(*name);
      if (!rule) {
        Logger::error(
            "{}: [plugin] string-audit must be entry-call, same-value or next-call",
            config->source());
        return plugin;
      }
      Logger::info("auditing the host's string lifetimes under the {} rule", *name);
      return ofxtest::auditStrings(
          plugin, *rule,
          config->get<bool>("plugin", "string-audit-fail").value_or(false));
    }
  } catch (const std::exception& e) {
    Logger::error("test configuration: {}", e.what());
  }
  return plugin;
}

// the two mandated functions
OfxPlugin* OfxGetPlugin(int nth) {
  Logger::info("OfxGetPlugin - start()");
  Logger::info("  asking for {}th plugin", nth);
  if (nth != 0)
    Logger::error("requested plugin {} is more than the number of plugins in the file",
                  nth);
  Logger::info("OfxGetPlugin - stop");

  static OfxPlugin* const plugin = configured(&basicPlugin);
  if (nth == 0)
    return plugin;
  return 0;
}

int OfxGetNumberOfPlugins(void) {
  Logger::info("OfxGetNumberOfPlugins - start()");
  Logger::info("OfxGetNumberOfPlugins - stop");
  return 1;
}
