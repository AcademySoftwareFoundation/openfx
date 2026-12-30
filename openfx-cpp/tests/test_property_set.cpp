// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

// openfx::host::PropertySet: the metadata-driven property store and the
// OfxPropertySuiteV1 over it.

#include <ofxCore.h>
#include <ofxImageEffect.h>
#include <ofxParam.h>
#include <ofxProperty.h>
#include <openfx/host/ofxPropertySet.h>
#include <openfx/ofxPropsAccess.h>

#include <cfloat>
#include <climits>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "harness.h"

using openfx::host::PropertySet;

namespace {

// The property a test writes that the metadata says nothing about.
constexpr const char* kUndeclared = "OrgExampleHostPropSomethingOfOurOwn";

}  // namespace

TEST_CASE(propertyset_defines_the_named_set_from_the_metadata) {
  PropertySet clip("ClipDescriptor");
  CHECK(clip.has(kOfxPropName));
  CHECK(clip.has(kOfxImageClipPropOptional));
  CHECK(!clip.has(kOfxImageEffectPropFrameRate));  // that is a clip instance property
  CHECK_THROWS_AS(PropertySet("NoSuchPropertySet"), std::runtime_error);
}

TEST_CASE(propertyset_takes_each_propertys_type_from_the_metadata) {
  PropertySet param("ParamDouble");
  CHECK(param.find(kOfxPropName)->type == PropertySet::Type::String);
  CHECK(param.find(kOfxParamPropIncrement)->type == PropertySet::Type::Double);
  CHECK(param.find(kOfxParamPropDigits)->type == PropertySet::Type::Int);
  CHECK(param.find(kOfxParamPropCanUndo)->type == PropertySet::Type::Int);  // bool
  CHECK(param.find(kOfxParamPropDataPtr)->type == PropertySet::Type::Pointer);
  // A multi-typed property takes its type from the first write instead.
  CHECK(!param.has(kOfxParamPropDefault));
}

TEST_CASE(propertyset_takes_each_propertys_dimension_from_the_metadata) {
  PropertySet param("ParamDouble");
  CHECK(param.find(kOfxParamPropIncrement)->dimension == 1);
  CHECK(param.find(kOfxParamPropInteractMinimumSize)->dimension == 2);
  PropertySet effect("EffectDescriptor");
  CHECK(effect.find(kOfxImageEffectPropSupportedContexts)->dimension == 0);
  int n = -1;
  CHECK(effect.dimension(kOfxImageEffectPropSupportedContexts, &n) == kOfxStatOK);
  CHECK(n == 0);  // a variable-dimension property starts empty
}

TEST_CASE(propertyset_seeds_the_spec_defaults_from_the_metadata) {
  PropertySet effect("EffectDescriptor");
  CHECK(effect.getInt(kOfxImageEffectPropSupportsTiles) == 1);
  CHECK(effect.getString(kOfxImageEffectPluginRenderThreadSafety) ==
        kOfxImageEffectRenderInstanceSafe);
  PropertySet param("ParamDouble");
  CHECK(param.getInt(kOfxParamPropDigits) == 2);
  CHECK(param.getDouble(kOfxParamPropIncrement) == 1.0);
  CHECK(param.getString(kOfxParamPropDoubleType) == kOfxParamDoubleTypePlain);
  // One default per dimension where the spec gives one.
  CHECK(param.getDouble(kOfxParamPropInteractMinimumSize, 0) == 10.0);
  CHECK(param.getDouble(kOfxParamPropInteractMinimumSize, 1) == 10.0);
  // A property with no default in the spec starts at zero.
  CHECK(param.getInt(kOfxParamPropSecret) == 0);
}

TEST_CASE(propertyset_predefines_a_required_property_without_a_default) {
  PropertySet instance("EffectInstance");
  CHECK(instance.has(kOfxImageEffectPropContext));
  CHECK(instance.getString(kOfxImageEffectPropContext, 0, "unset").empty());
  PropertySet host("ImageEffectHost");
  CHECK(host.has(kOfxImageEffectPropSupportsOverlays));
  CHECK(host.getInt(kOfxImageEffectPropSupportsOverlays, 0, -1) == 0);
}

TEST_CASE(propertyset_leaves_an_optional_property_without_a_default_unset) {
  PropertySet host("ImageEffectHost");
  const OfxPropertySuiteV1* suite = PropertySet::suite();
  CHECK(!host.has(kOfxImageEffectHostPropNativeOrigin));
  char* value = nullptr;
  CHECK(suite->propGetString(host.handle(), kOfxImageEffectHostPropNativeOrigin, 0,
                             &value) == kOfxStatErrUnknown);
  int n = -1;
  CHECK(suite->propGetDimension(host.handle(), kOfxImageEffectHostPropNativeOrigin, &n) ==
        kOfxStatErrUnknown);
  const openfx::PropertyAccessor props(host.handle(), suite);
  CHECK(!props.find<openfx::PropId::OfxImageEffectHostPropNativeOrigin>());

  // Host code that supports the property sets it.
  const std::size_t before = host.writes();
  CHECK(host.set(kOfxImageEffectHostPropNativeOrigin, 0,
                 kOfxHostNativeOriginBottomLeft) == kOfxStatOK);
  CHECK(host.writes() == before + 1);
  CHECK(host.find(kOfxImageEffectHostPropNativeOrigin)->type ==
        PropertySet::Type::String);
  const auto origin = props.find<openfx::PropId::OfxImageEffectHostPropNativeOrigin>();
  CHECK(origin && std::string_view(*origin) == kOfxHostNativeOriginBottomLeft);
}

TEST_CASE(propertyset_creates_an_optional_property_when_the_plugin_writes_it) {
  PropertySet desc("EffectDescriptor");
  const OfxPropertySuiteV1* suite = PropertySet::suite();
  CHECK(!desc.has(kOfxPropVersionLabel));
  const std::size_t before = desc.writes();
  CHECK(suite->propSetString(desc.handle(), kOfxPropVersionLabel, 0, "1.2") ==
        kOfxStatOK);
  const char* depths[2] = {kOfxBitDepthByte, kOfxBitDepthFloat};
  CHECK(suite->propSetStringN(desc.handle(), kOfxOpenGLPropPixelDepth, 2, depths) ==
        kOfxStatOK);
  CHECK(desc.writes() == before + 3);
  CHECK(desc.getString(kOfxPropVersionLabel) == "1.2");
  int n = 0;
  CHECK(desc.dimension(kOfxOpenGLPropPixelDepth, &n) == kOfxStatOK);
  CHECK(n == 2);
  CHECK(desc.getString(kOfxOpenGLPropPixelDepth, 1) == kOfxBitDepthFloat);
}

TEST_CASE(propertyset_starts_a_plugins_optional_list_empty) {
  const OfxPropertySuiteV1* suite = PropertySet::suite();
  PropertySet choice("ParamStrChoice");
  for (const char* name : {kOfxParamPropChoiceOrder, kOfxParamPropChoiceEnum}) {
    int n = -1;
    CHECK(suite->propGetDimension(choice.handle(), name, &n) == kOfxStatOK);
    CHECK(n == 0);
  }
}

TEST_CASE(propertyset_seeds_an_optional_property_that_has_a_default) {
  PropertySet desc("EffectDescriptor");
  CHECK(desc.getString(kOfxImageEffectPropCPURenderSupported) == "true");
  CHECK(desc.getString(kOfxImageEffectPropMetalTextureSupported) == "false");
  CHECK(desc.getString(kOfxImageEffectPropCudaRenderSupported) == "false");
  PropertySet host("ImageEffectHost");
  CHECK(host.getString(kOfxImageEffectPropCPURenderSupported) == "true");
  CHECK(host.getString(kOfxImageEffectPropMetalTextureSupported) == "false");
  CHECK(desc.getString(kOfxImageEffectPropColourManagementStyle) ==
        kOfxImageEffectColourManagementNone);
  // A property of any dimension starts with as many values as its default.
  int n = 0;
  CHECK(desc.dimension(kOfxPropVersion, &n) == kOfxStatOK);
  CHECK(n == 1);
  CHECK(desc.getInt(kOfxPropVersion) == 0);
}

TEST_CASE(propertyset_seeds_each_dimension_label_of_its_parameter) {
  PropertySet d2("ParamDouble2D");
  int n = 0;
  CHECK(d2.dimension(kOfxParamPropDimensionLabel, &n) == kOfxStatOK);
  CHECK(n == 2);
  CHECK(d2.getString(kOfxParamPropDimensionLabel, 0) == "x");
  CHECK(d2.getString(kOfxParamPropDimensionLabel, 1) == "y");
  PropertySet i3("ParamInteger3D");
  CHECK(i3.dimension(kOfxParamPropDimensionLabel, &n) == kOfxStatOK);
  CHECK(n == 3);
  CHECK(i3.getString(kOfxParamPropDimensionLabel, 2) == "z");
}

TEST_CASE(propertyset_instance_takes_an_optional_property_from_its_descriptor) {
  PropertySet desc("EffectDescriptor");
  PropertySet unset("EffectInstance", &desc);
  CHECK(unset.getString(kOfxImageEffectPropColourManagementStyle) ==
        kOfxImageEffectColourManagementNone);

  desc.set(kOfxImageEffectPropColourManagementStyle, 0,
           kOfxImageEffectColourManagementCore);
  desc.set(kOfxImageEffectPropCPURenderSupported, 0, "false");
  PropertySet instance("EffectInstance", &desc);
  CHECK(instance.getString(kOfxImageEffectPropColourManagementStyle) ==
        kOfxImageEffectColourManagementCore);
  CHECK(instance.getString(kOfxImageEffectPropCPURenderSupported) == "false");
}

TEST_CASE(propertyset_reads_fall_through_to_the_parent) {
  PropertySet parent("ClipDescriptor");
  parent.set(kUndeclared, 0, 7);
  PropertySet child("ClipInstance", &parent);
  CHECK(child.getInt(kUndeclared) == 7);
  CHECK(child.find(kUndeclared) != nullptr);
  // Writing shadows the parent's definition and leaves the parent alone.
  CHECK(child.set(kUndeclared, 0, 9) == kOfxStatOK);
  CHECK(child.getInt(kUndeclared) == 9);
  CHECK(parent.getInt(kUndeclared) == 7);
}

TEST_CASE(propertyset_shadows_a_parents_property_with_its_values) {
  PropertySet parent("ClipDescriptor");
  parent.define(kUndeclared, PropertySet::Type::Int, 2);
  parent.set(kUndeclared, 0, 1);
  parent.set(kUndeclared, 1, 2);
  PropertySet child("ClipInstance", &parent);
  // Writing one index keeps the parent's type, dimension and other values.
  CHECK(child.set(kUndeclared, 1, 5) == kOfxStatOK);
  CHECK(child.getInt(kUndeclared, 0) == 1);
  CHECK(child.getInt(kUndeclared, 1) == 5);
  CHECK(child.set(kUndeclared, 2, 0) == kOfxStatErrBadIndex);
  // An inherited property can also be reset without touching the parent's value.
  PropertySet other("ClipInstance", &parent);
  CHECK(other.reset(kUndeclared) == kOfxStatOK);
  CHECK(other.getInt(kUndeclared, 1) == 0);
  CHECK(parent.getInt(kUndeclared, 1) == 2);
}

TEST_CASE(propertyset_seeds_shared_properties_from_the_parent) {
  PropertySet parent("ClipDescriptor");
  parent.set(kOfxPropLabel, 0, "Source");
  parent.set(kOfxImageClipPropOptional, 0, 1);
  PropertySet child("ClipInstance", &parent);
  CHECK(child.getString(kOfxPropLabel) == "Source");
  CHECK(child.getInt(kOfxImageClipPropOptional) == 1);
  // The copy is taken once: a later write to the parent does not reach it.
  parent.set(kOfxPropLabel, 0, "Renamed");
  CHECK(child.getString(kOfxPropLabel) == "Source");
}

TEST_CASE(propertyset_creates_an_undeclared_property_from_the_value) {
  PropertySet set("ClipDescriptor");
  CHECK(set.set(kUndeclared, 0, 1.5) == kOfxStatOK);
  CHECK(set.find(kUndeclared)->type == PropertySet::Type::Double);
  CHECK(set.getDouble(kUndeclared) == 1.5);
  // The property has no declared dimension, so it grows to the index written.
  CHECK(set.set(kUndeclared, 3, 2.5) == kOfxStatOK);
  int n = 0;
  CHECK(set.dimension(kUndeclared, &n) == kOfxStatOK);
  CHECK(n == 4);
  CHECK(set.getDouble(kUndeclared, 3) == 2.5);
}

TEST_CASE(propertyset_creates_a_declared_property_with_its_metadata_type) {
  // A property that the metadata knows but this set does not list keeps its
  // type, whatever the type of the value written.
  PropertySet set("ClipDescriptor");
  CHECK(set.set(kOfxPropTime, 0, 3) == kOfxStatOK);
  CHECK(set.find(kOfxPropTime)->type == PropertySet::Type::Double);
  CHECK(set.getDouble(kOfxPropTime) == 3.0);
}

TEST_CASE(propertyset_reports_a_type_mismatch) {
  PropertySet set("ClipDescriptor");
  CHECK(set.set(kOfxImageClipPropOptional, 0, "yes") == kOfxStatErrValue);
  char* text = nullptr;
  CHECK(set.get(kOfxImageClipPropOptional, 0, &text) == kOfxStatErrValue);
  void* pointer = nullptr;
  CHECK(set.get(kOfxPropName, 0, &pointer) == kOfxStatErrValue);
  int number = 0;
  CHECK(set.get(kOfxPropName, 0, &number) == kOfxStatErrValue);
}

TEST_CASE(propertyset_reports_a_bad_index) {
  PropertySet set("ClipDescriptor");
  CHECK(set.set(kOfxPropName, -1, "x") == kOfxStatErrBadIndex);
  CHECK(set.set(kOfxPropName, 1, "x") == kOfxStatErrBadIndex);  // dimension is 1
  char* text = nullptr;
  CHECK(set.get(kOfxPropName, -1, &text) == kOfxStatErrBadIndex);
  CHECK(set.get(kOfxPropName, 1, &text) == kOfxStatErrBadIndex);
}

TEST_CASE(propertyset_reports_an_unknown_property) {
  PropertySet set("ClipDescriptor");
  int value = 0;
  CHECK(set.get("OrgExampleHostPropNeverWritten", 0, &value) == kOfxStatErrUnknown);
  int n = 0;
  CHECK(set.dimension("OrgExampleHostPropNeverWritten", &n) == kOfxStatErrUnknown);
  CHECK(set.reset("OrgExampleHostPropNeverWritten") == kOfxStatErrUnknown);
}

TEST_CASE(propertyset_coerces_between_int_and_double) {
  PropertySet set("ParamDouble");
  CHECK(set.set(kOfxParamPropIncrement, 0, 3) == kOfxStatOK);  // int into a double
  CHECK(set.getDouble(kOfxParamPropIncrement) == 3.0);
  int asInt = 0;
  CHECK(set.get(kOfxParamPropIncrement, 0, &asInt) == kOfxStatOK);
  CHECK(asInt == 3);
  CHECK(set.set(kOfxParamPropDigits, 0, 2.7) == kOfxStatOK);  // double into an int
  CHECK(set.getInt(kOfxParamPropDigits) == 2);
  double asDouble = 0;
  CHECK(set.get(kOfxParamPropDigits, 0, &asDouble) == kOfxStatOK);
  CHECK(asDouble == 2.0);
}

TEST_CASE(propertyset_refuses_a_double_that_an_int_cannot_hold) {
  using Limits = std::numeric_limits<double>;
  PropertySet set("ParamDouble");
  set.set(kOfxParamPropDigits, 0, 5);
  for (double value : {Limits::quiet_NaN(), Limits::infinity(), -Limits::infinity(),
                       DBL_MAX, -DBL_MAX, INT_MAX + 1.0, INT_MIN - 1.0}) {
    CHECK(set.set(kOfxParamPropDigits, 0, value) == kOfxStatErrValue);
    CHECK(set.getInt(kOfxParamPropDigits) == 5);  // unchanged
    CHECK(set.set(kOfxParamPropIncrement, 0, value) == kOfxStatOK);
    int asInt = 7;
    CHECK(set.get(kOfxParamPropIncrement, 0, &asInt) == kOfxStatErrValue);
    CHECK(asInt == 7);
  }
  // The ends of the range fit, including a fraction that is dropped.
  CHECK(set.set(kOfxParamPropDigits, 0, INT_MAX + 0.5) == kOfxStatOK);
  CHECK(set.getInt(kOfxParamPropDigits) == INT_MAX);
  CHECK(set.set(kOfxParamPropDigits, 0, INT_MIN - 0.5) == kOfxStatOK);
  CHECK(set.getInt(kOfxParamPropDigits) == INT_MIN);
}

TEST_CASE(propertyset_resets_a_property_to_its_declared_default) {
  PropertySet set("ParamDouble");
  set.set(kOfxParamPropInteractMinimumSize, 0, 20.0);
  set.set(kOfxParamPropInteractMinimumSize, 1, 30.0);
  CHECK(set.reset(kOfxParamPropInteractMinimumSize) == kOfxStatOK);
  CHECK(set.getDouble(kOfxParamPropInteractMinimumSize, 0) == 10.0);
  CHECK(set.getDouble(kOfxParamPropInteractMinimumSize, 1) == 10.0);
  int n = 0;
  CHECK(set.dimension(kOfxParamPropInteractMinimumSize, &n) == kOfxStatOK);
  CHECK(n == 2);

  // A property whose default is not zero is reset to that default too.
  PropertySet clip("ClipDescriptor");
  clip.set(kOfxImageEffectPropSupportsTiles, 0, 0);
  CHECK(clip.getInt(kOfxImageEffectPropSupportsTiles) == 0);
  CHECK(clip.reset(kOfxImageEffectPropSupportsTiles) == kOfxStatOK);
  CHECK(clip.getInt(kOfxImageEffectPropSupportsTiles) == 1);

  set.set(kUndeclared, 2, "third");  // variable dimension: reset empties it
  CHECK(set.reset(kUndeclared) == kOfxStatOK);
  CHECK(set.dimension(kUndeclared, &n) == kOfxStatOK);
  CHECK(n == 0);
}

TEST_CASE(propertyset_defines_a_property_of_its_own) {
  PropertySet set("ClipDescriptor");
  set.define("OrgExampleHostPropRegion", PropertySet::Type::Double, 4);
  CHECK(set.find("OrgExampleHostPropRegion")->dimension == 4);
  int n = 0;
  CHECK(set.dimension("OrgExampleHostPropRegion", &n) == kOfxStatOK);
  CHECK(n == 4);
  CHECK(set.set("OrgExampleHostPropRegion", 3, 1.0) == kOfxStatOK);
  CHECK(set.set("OrgExampleHostPropRegion", 4, 1.0) == kOfxStatErrBadIndex);
}

TEST_CASE(propertyset_for_an_action_defines_that_actions_arguments) {
  PropertySet in = PropertySet::forAction(kOfxImageEffectActionRender, "inArgs");
  CHECK(in.has(kOfxPropTime));
  CHECK(in.find(kOfxImageEffectPropRenderWindow)->dimension == 4);
  CHECK(in.find(kOfxImageEffectPropRenderScale)->dimension == 2);
  CHECK(in.find(kOfxImageEffectPropRenderWindow)->type == PropertySet::Type::Int);

  PropertySet out =
      PropertySet::forAction(kOfxImageEffectActionGetRegionOfDefinition, "outArgs");
  CHECK(out.has(kOfxImageEffectPropRegionOfDefinition));
  CHECK(!out.has(kOfxPropTime));  // kOfxPropTime is an in-arg
}

TEST_CASE(propertyset_for_an_unknown_action_is_empty) {
  PropertySet none = PropertySet::forAction("OfxActionNoSuchThing", "inArgs");
  CHECK(!none.has(kOfxPropTime));
  PropertySet neither = PropertySet::forAction(kOfxImageEffectActionRender, "outArgs");
  CHECK(!neither.has(kOfxPropTime));  // Render has no out-args at all
}

TEST_CASE(propertyset_seeds_action_arguments_with_their_defaults) {
  PropertySet in = PropertySet::forAction(kOfxImageEffectActionRender, "inArgs");
  CHECK(in.getString(kOfxImageEffectPropCudaRenderSupported) == "false");
  PropertySet roi =
      PropertySet::forAction(kOfxImageEffectActionGetRegionsOfInterest, "inArgs");
  CHECK(roi.getString(kOfxImageEffectPropThumbnailRender) == "false");
}

TEST_CASE(propertyset_for_an_action_leaves_optional_arguments_without_a_default_unset) {
  PropertySet render = PropertySet::forAction(kOfxImageEffectActionRender, "inArgs");
  CHECK(!render.has(kOfxImageEffectPropCudaEnabled));
  int enabled = -1;
  CHECK(PropertySet::suite()->propGetInt(render.handle(), kOfxImageEffectPropCudaEnabled,
                                         0, &enabled) == kOfxStatErrUnknown);
  CHECK(render.set(kOfxImageEffectPropCudaEnabled, 0, 1) == kOfxStatOK);
  CHECK(render.find(kOfxImageEffectPropCudaEnabled)->type == PropertySet::Type::Int);
  CHECK(render.getInt(kOfxImageEffectPropCudaEnabled) == 1);
}

TEST_CASE(propertyset_reads_convenience_values_with_a_fallback) {
  PropertySet set("ClipDescriptor");
  CHECK(set.getInt("OrgExampleHostPropMissing", 0, 42) == 42);
  CHECK(set.getDouble("OrgExampleHostPropMissing", 0, 2.5) == 2.5);
  CHECK(set.getString("OrgExampleHostPropMissing", 0, "fallback") == "fallback");
  set.set(kOfxImageEffectPropSupportedComponents, 0, kOfxImageComponentRGBA);
  set.set(kOfxImageEffectPropSupportedComponents, 1, kOfxImageComponentAlpha);
  const std::vector<std::string> components =
      set.getStrings(kOfxImageEffectPropSupportedComponents);
  CHECK(components.size() == 2);
  CHECK(components[1] == kOfxImageComponentAlpha);
  CHECK(set.getStrings("OrgExampleHostPropMissing").empty());
}

TEST_CASE(propertyset_dumps_its_properties) {
  PropertySet set("ClipDescriptor");
  set.set(kOfxPropName, 0, "Source");
  const std::string dump = set.dump("  ");
  CHECK(dump.find("OfxPropName = \"Source\"") != std::string::npos);
  CHECK(dump.find("  ") == 0);
}

TEST_CASE(propertyset_handle_round_trips) {
  PropertySet set("ClipDescriptor");
  CHECK(PropertySet::from(set.handle()) == &set);
}

TEST_CASE(property_suite_round_trips_every_type) {
  PropertySet set("ParamDouble");
  OfxPropertySetHandle handle = set.handle();
  const OfxPropertySuiteV1* suite = PropertySet::suite();

  CHECK(suite->propSetString(handle, kOfxPropName, 0, "gain") == kOfxStatOK);
  char* name = nullptr;
  CHECK(suite->propGetString(handle, kOfxPropName, 0, &name) == kOfxStatOK);
  CHECK(std::string(name) == "gain");

  CHECK(suite->propSetDouble(handle, kOfxParamPropIncrement, 0, 0.25) == kOfxStatOK);
  double increment = 0;
  CHECK(suite->propGetDouble(handle, kOfxParamPropIncrement, 0, &increment) ==
        kOfxStatOK);
  CHECK(increment == 0.25);

  CHECK(suite->propSetInt(handle, kOfxParamPropDigits, 0, 4) == kOfxStatOK);
  int digits = 0;
  CHECK(suite->propGetInt(handle, kOfxParamPropDigits, 0, &digits) == kOfxStatOK);
  CHECK(digits == 4);

  int owned = 0;
  CHECK(suite->propSetPointer(handle, kOfxParamPropDataPtr, 0, &owned) == kOfxStatOK);
  void* pointer = nullptr;
  CHECK(suite->propGetPointer(handle, kOfxParamPropDataPtr, 0, &pointer) == kOfxStatOK);
  CHECK(pointer == &owned);
}

TEST_CASE(property_suite_round_trips_whole_properties) {
  PropertySet set("ParamDouble");
  OfxPropertySetHandle handle = set.handle();
  const OfxPropertySuiteV1* suite = PropertySet::suite();

  const double sizes[2] = {3.0, 4.0};
  CHECK(suite->propSetDoubleN(handle, kOfxParamPropInteractMinimumSize, 2, sizes) ==
        kOfxStatOK);
  double back[2] = {0, 0};
  CHECK(suite->propGetDoubleN(handle, kOfxParamPropInteractMinimumSize, 2, back) ==
        kOfxStatOK);
  CHECK(back[0] == 3.0);
  CHECK(back[1] == 4.0);

  const int flags[1] = {1};
  CHECK(suite->propSetIntN(handle, kOfxParamPropSecret, 1, flags) == kOfxStatOK);
  int flagsBack[1] = {0};
  CHECK(suite->propGetIntN(handle, kOfxParamPropSecret, 1, flagsBack) == kOfxStatOK);
  CHECK(flagsBack[0] == 1);

  const char* labels[1] = {"Gain"};
  CHECK(suite->propSetStringN(handle, kOfxPropLabel, 1, labels) == kOfxStatOK);
  char* labelsBack[1] = {nullptr};
  CHECK(suite->propGetStringN(handle, kOfxPropLabel, 1, labelsBack) == kOfxStatOK);
  CHECK(std::string(labelsBack[0]) == "Gain");

  int owned = 0;
  void* pointers[1] = {&owned};
  CHECK(suite->propSetPointerN(handle, kOfxParamPropDataPtr, 1, pointers) == kOfxStatOK);
  void* pointersBack[1] = {nullptr};
  CHECK(suite->propGetPointerN(handle, kOfxParamPropDataPtr, 1, pointersBack) ==
        kOfxStatOK);
  CHECK(pointersBack[0] == &owned);
}

TEST_CASE(property_suite_resets_and_reports_dimensions) {
  PropertySet set("ParamDouble");
  OfxPropertySetHandle handle = set.handle();
  const OfxPropertySuiteV1* suite = PropertySet::suite();

  int dimension = 0;
  CHECK(suite->propGetDimension(handle, kOfxParamPropInteractMinimumSize, &dimension) ==
        kOfxStatOK);
  CHECK(dimension == 2);
  CHECK(suite->propSetDouble(handle, kOfxParamPropInteractMinimumSize, 1, 8.0) ==
        kOfxStatOK);
  CHECK(suite->propReset(handle, kOfxParamPropInteractMinimumSize) == kOfxStatOK);
  CHECK(set.getDouble(kOfxParamPropInteractMinimumSize, 1) == 10.0);  // the default
  CHECK(suite->propGetDimension(handle, "OrgExampleHostPropMissing", &dimension) ==
        kOfxStatErrUnknown);
}

TEST_CASE(property_suite_rejects_a_null_handle) {
  const OfxPropertySuiteV1* suite = PropertySet::suite();
  int value = 0;
  CHECK(suite->propSetInt(nullptr, kOfxParamPropDigits, 0, 1) == kOfxStatErrBadHandle);
  CHECK(suite->propGetInt(nullptr, kOfxParamPropDigits, 0, &value) ==
        kOfxStatErrBadHandle);
  CHECK(suite->propSetString(nullptr, kOfxPropName, 0, "x") == kOfxStatErrBadHandle);
  CHECK(suite->propSetDouble(nullptr, kOfxParamPropIncrement, 0, 1.0) ==
        kOfxStatErrBadHandle);
  CHECK(suite->propSetPointer(nullptr, kOfxParamPropDataPtr, 0, nullptr) ==
        kOfxStatErrBadHandle);
  CHECK(suite->propReset(nullptr, kOfxPropName) == kOfxStatErrBadHandle);
  CHECK(suite->propGetDimension(nullptr, kOfxPropName, &value) == kOfxStatErrBadHandle);
  const int one = 1;
  CHECK(suite->propSetIntN(nullptr, kOfxParamPropDigits, 1, &one) ==
        kOfxStatErrBadHandle);
  CHECK(suite->propGetIntN(nullptr, kOfxParamPropDigits, 1, &value) ==
        kOfxStatErrBadHandle);
}
