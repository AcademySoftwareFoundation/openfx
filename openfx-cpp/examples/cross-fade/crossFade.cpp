// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

// Cross fade: a transition, which goes from one clip to another over time. It shows an
// effect with two inputs, the parameter that a host uses to drive a transition, and
// isIdentity().

#include <ofxImageEffect.h>

#include <string_view>

#include "../shared/blendImages.h"
#include "openfx/plugin/ofxEffect.h"
#include "openfx/plugin/ofxPluginBase.h"
#include "openfx/plugin/ofxProcessing.h"

namespace ofx = openfx::plugin;

namespace {

constexpr const char* kFromClip = kOfxImageEffectTransitionSourceFromClipName;
constexpr const char* kToClip = kOfxImageEffectTransitionSourceToClipName;

// How far through the transition we are, from 0 to 1.
constexpr const char* kTransitionParam = kOfxImageEffectTransitionParamName;

class CrossFadePlugin : public ofx::ImageEffectPlugin {
 public:
  static constexpr const char* kIdentifier = "org.openeffects.cpp.crossFade";

 protected:
  OfxStatus describe(ofx::ImageEffect& effect) override {
    effect.descriptor()
        .setLabel("C++ Cross Fade")
        .setGrouping("OFX Example (C++)")
        .setSupportedContexts(
            {kOfxImageEffectContextTransition, kOfxImageEffectContextGeneral})
        .setSupportedPixelDepths({kOfxBitDepthByte, kOfxBitDepthShort, kOfxBitDepthFloat})
        .setRenderThreadSafety(kOfxImageEffectRenderFullySafe)
        .setHostFrameThreading(false);
    return kOfxStatOK;
  }

  OfxStatus describeInContext(ofx::ImageEffect& effect,
                              std::string_view context) override {
    for (const char* clip : {kFromClip, kToClip, kOfxImageEffectOutputClipName})
      effect.defineClip(clip).setSupportedComponents(
          {kOfxImageComponentRGBA, kOfxImageComponentAlpha});

    auto transition = effect.params().defineDouble(kTransitionParam);
    // In the transition context, the host sets this parameter, and the plugin must define
    // it and nothing more. In the general context, the user animates it like any other.
    if (context == kOfxImageEffectContextGeneral)
      transition.setLabel("Transition")
          .setHint("How far to fade from the first clip to the second")
          .setDefaultValue(0)
          .setRange(0, 1)
          .setDisplayRange(0, 1);
    return kOfxStatOK;
  }

  // Tells the host if the output is the same as an input, so that the host can use the
  // input and skip the render. Here that is so at each end of the transition.
  OfxStatus isIdentity(ofx::ImageEffect& effect, ofx::ActionArgs& in,
                       ofx::ActionArgs& out) override {
    const OfxTime time =
        in.as<ofx::propsets::ImageEffectActionIsIdentity_InArgs>().time();
    const double blend = blendAt(effect, time);
    if (blend > 0 && blend < 1)
      return kOfxStatReplyDefault;
    out.as<ofx::propsets::ImageEffectActionIsIdentity_OutArgs>()
        .setName(blend <= 0 ? kFromClip : kToClip)
        .setTime(time);
    return kOfxStatOK;
  }

  OfxStatus render(ofx::ImageEffect& effect, ofx::ActionArgs& args) override {
    const auto in = args.as<ofx::propsets::ImageEffectActionRender_InArgs>();
    const OfxTime time = in.time();
    const ofx::Image dst = effect.clip(kOfxImageEffectOutputClipName).getImage(time);
    if (!dst)
      return kOfxStatFailed;
    return examples::blendImages(ofx::PixelProcessor(suites(), effect), in.renderWindow(),
                                 dst, effect.clip(kFromClip).getImage(time),
                                 effect.clip(kToClip).getImage(time),
                                 static_cast<float>(blendAt(effect, time)));
  }

 private:
  static double blendAt(const ofx::ImageEffect& effect, OfxTime time) {
    return effect.params().get<ofx::DoubleParam>(kTransitionParam).getValueAtTime(time);
  }
};

using Entry = ofx::PluginEntry<CrossFadePlugin>;

}  // namespace

int OfxGetNumberOfPlugins(void) { return Entry::numberOfPlugins(); }
OfxPlugin* OfxGetPlugin(int nth) { return Entry::get(nth); }
