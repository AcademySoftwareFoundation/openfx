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

#include <utility>

namespace testhost {

namespace {

openfx::ColourManagementStyle gColourManagementStyle =
    openfx::ColourManagementStyle::None;
bool gMetalRender = false;
bool gCudaRender = false;
std::string gHostName = "org.openeffects.testhost";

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

    suites().add(kOfxPropertySuite, 1, openfx::host::PropertySet::suite());
    suites().add(kOfxImageEffectSuite, 1, openfx::host::effectSuite());
    suites().add(kOfxParameterSuite, 1, openfx::host::paramSuite());
    // Overlay interacts: the effect's interact suite, and the OFX 1.5 draw
    // suite that a V2 overlay uses to draw. The host has no display, so the draw
    // suite records what the plugin drew (see --interact in README.md).
    suites().add(kOfxInteractSuite, 1, openfx::host::interactSuite());
    suites().add(kOfxDrawSuite, 1, openfx::host::drawSuite());
    openfx::host::addDefaultSuites(suites());
  }
};

}  // namespace

void setColourManagementStyle(openfx::ColourManagementStyle style) {
  gColourManagementStyle = style;
}

openfx::ColourManagementStyle colourManagementStyle() { return gColourManagementStyle; }

void setHostName(std::string name) { gHostName = std::move(name); }

void setMetalRender(bool on) { gMetalRender = on; }

bool metalRender() { return gMetalRender; }

void setCudaRender(bool on) { gCudaRender = on; }

bool cudaRender() { return gCudaRender; }

openfx::host::Host& host() {
  static TestHost instance;
  return instance;
}

}  // namespace testhost
