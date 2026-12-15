// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause
#include "Host.h"

#include <ofxColour.h>
#include <ofxImageEffect.h>
#include <ofxParam.h>
#include <ofxProperty.h>
#include <openfx/host/ofxDefaultSuites.h>
#include <openfx/host/ofxDrawSuiteHost.h>
#include <openfx/host/ofxEffect.h>
#include <openfx/host/ofxInteract.h>
#include <openfx/host/ofxPropertySet.h>

#include <set>
#include <utility>

namespace testhost {

namespace {

openfx::ColourManagementStyle gColourManagementStyle =
    openfx::ColourManagementStyle::None;
bool gMetalRender = false;
bool gCudaRender = false;
std::string gHostName = "org.openeffects.testhost";
std::set<std::string, std::less<>> gLeftOutSuites;
std::set<std::string, std::less<>> gFailingProperties;

// A property suite getter that fails for each --fail-property property, and
// otherwise calls the getter Get of the plugins' usual property suite.
template <auto Get, typename... Args>
OfxStatus failingGet(OfxPropertySetHandle set, const char* name, Args... args) {
  if (name && gFailingProperties.contains(name))
    return kOfxStatFailed;
  return (openfx::host::PropertySet::suite()->*Get)(set, name, args...);
}

// The property suite that plugins get.
const OfxPropertySuiteV1* propertySuite() {
  if (gFailingProperties.empty())
    return openfx::host::PropertySet::suite();
  static const OfxPropertySuiteV1 suite = [] {
    OfxPropertySuiteV1 s = *openfx::host::PropertySet::suite();
    s.propGetPointer = failingGet<&OfxPropertySuiteV1::propGetPointer>;
    s.propGetString = failingGet<&OfxPropertySuiteV1::propGetString>;
    s.propGetDouble = failingGet<&OfxPropertySuiteV1::propGetDouble>;
    s.propGetInt = failingGet<&OfxPropertySuiteV1::propGetInt>;
    s.propGetPointerN = failingGet<&OfxPropertySuiteV1::propGetPointerN>;
    s.propGetStringN = failingGet<&OfxPropertySuiteV1::propGetStringN>;
    s.propGetDoubleN = failingGet<&OfxPropertySuiteV1::propGetDoubleN>;
    s.propGetIntN = failingGet<&OfxPropertySuiteV1::propGetIntN>;
    return s;
  }();
  return &suite;
}

// The test host's identity, capabilities and suites. openfx::host::Host provides
// everything else that a host needs for the OfxHost struct.
struct TestHost : openfx::host::Host {
  TestHost() {
    accessor()
        .setType(kOfxTypeImageEffectHost)
        .setName(gHostName.c_str())
        .setLabel("OpenFX Test Host")
        .setVersion({1, 0, 0})
        .setVersionLabel("1.0")
        .setApiVersion({1, 5})  // the headers carry no numeric API version
        .setIsBackground(1)
        .setSupportsOverlays(1)
        .setSupportsMultiResolution(1)
        .setSupportsTiles(1)
        .setTemporalClipAccess(1)
        .setSupportedComponents(
            {kOfxImageComponentRGBA, kOfxImageComponentRGB, kOfxImageComponentAlpha})
        .setSupportedContexts({kOfxImageEffectContextFilter,
                               kOfxImageEffectContextGeneral,
                               kOfxImageEffectContextGenerator})
        .setSupportsMultipleClipDepths(0)
        .setSupportsMultipleClipPARs(0)
        .setSetableFrameRate(0)
        .setSetableFielding(0)
        .setSequentialRender(1)  // --frames renders strictly first to last
        .setSupportsStringAnimation(0)
        .setSupportsCustomInteract(0)
        .setSupportsChoiceAnimation(0)
        .setSupportsStrChoice(1)
        .setSupportsStrChoiceAnimation(0)
        .setSupportsBooleanAnimation(0)
        .setSupportsCustomAnimation(0)
        .setSupportsParametricAnimation(0)
        .setMaxParameters(-1)
        .setMaxPages(0)
        .setPageRowColumnCount({0, 0})
        .setHostOSHandle(nullptr)
        .setNativeOrigin(kOfxHostNativeOriginBottomLeft)
        .setRenderQualityDraft(0)
        .setSupportedPixelDepths({kOfxBitDepthByte, kOfxBitDepthShort, kOfxBitDepthFloat})
        .setOpenGLRenderSupported("false")
        .setOpenCLSupported("false")
        .setOpenCLRenderSupported("false")
        .setCudaRenderSupported(gCudaRender ? "true" : "false")
        .setCudaStreamSupported(gCudaRender ? "true" : "false")
        .setMetalRenderSupported(gMetalRender ? "true" : "false")
        .setCpuRenderSupported("true")
        .setColourManagementStyle(
            openfx::colourManagementStyleName(gColourManagementStyle));
    // The native config, which defines the colourspace names that the host and
    // plugin use. The host supports only the config that the headers define, and
    // no OCIO config at all.
    if (gColourManagementStyle != openfx::ColourManagementStyle::None)
      accessor().setColourManagementAvailableConfigs({kOfxConfigIdentifier});

    suites().add(kOfxPropertySuite, 1, propertySuite());
    suites().add(kOfxImageEffectSuite, 1, openfx::host::effectSuite());
    suites().add(kOfxParameterSuite, 1, openfx::host::paramSuite());
    // Overlay interacts: the effect's interact suite, and the OFX 1.5 draw
    // suite that a V2 overlay uses to draw. The host has no display, so the draw
    // suite records what the plugin drew (see --interact in README.md).
    suites().add(kOfxInteractSuite, 1, openfx::host::interactSuite());
    suites().add(kOfxDrawSuite, 1, openfx::host::drawSuite());
    openfx::host::addDefaultSuites(suites());
    for (const auto& name : gLeftOutSuites)
      if (!std::erase_if(suites().suites,
                         [&](const auto& suite) { return suite.first.name == name; }))
        openfx::Logger::warn("--without-suite {}: the host has no such suite", name);
  }
};

}  // namespace

void setColourManagementStyle(openfx::ColourManagementStyle style) {
  gColourManagementStyle = style;
}

openfx::ColourManagementStyle colourManagementStyle() { return gColourManagementStyle; }

void setHostName(std::string name) { gHostName = std::move(name); }

void leaveOutSuite(std::string name) { gLeftOutSuites.insert(std::move(name)); }

void failPropertyReads(std::string name) { gFailingProperties.insert(std::move(name)); }

void setMetalRender(bool on) { gMetalRender = on; }

bool metalRender() { return gMetalRender; }

void setCudaRender(bool on) { gCudaRender = on; }

bool cudaRender() { return gCudaRender; }

openfx::host::Host& host() {
  static TestHost instance;
  return instance;
}

}  // namespace testhost
