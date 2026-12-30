// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

// Gain with mask: multiplies the colours of an image, optionally through a mask. It shows
// a group of parameters, a parameter that enables others, an optional input, and one
// function that render() and isIdentity() share, so that they can't disagree.

#include <ofxImageEffect.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <string_view>

#include "../shared/pixelMath.h"
#include "openfx/ofxEnums.h"
#include "openfx/plugin/ofxEffect.h"
#include "openfx/plugin/ofxPluginBase.h"
#include "openfx/plugin/ofxProcessing.h"

namespace ofx = openfx::plugin;
using openfx::Context;
using openfx::PixelDepth;

namespace {

constexpr const char* kSourceClip = kOfxImageEffectSimpleSourceClipName;
constexpr const char* kMaskClip = "Mask";

constexpr const char* kScaleParam = "scale";
constexpr const char* kComponentsGroup = "componentScales";
constexpr const char* kScaleComponentsParam = "scaleComponents";

struct ComponentParam {
  const char* name;
  const char* label;
};
constexpr std::array<ComponentParam, 3> kComponentParams{
    {{"scaleR", "Red"}, {"scaleG", "Green"}, {"scaleB", "Blue"}}};

// What to multiply red, green and blue by. Alpha is never scaled, so the image stays
// opaque or premultiplied if it was before.
using Scales = std::array<float, 3>;

Scales scalesAt(const ofx::ImageEffect& effect, OfxTime time) {
  const ofx::ParamSet params = effect.params();
  Scales scales;
  scales.fill(
      static_cast<float>(params.get<ofx::DoubleParam>(kScaleParam).getValueAtTime(time)));
  // This parameter can't be animated.
  if (params.get<ofx::BooleanParam>(kScaleComponentsParam).getValue())
    for (int c = 0; c < 3; ++c)
      scales[c] *= static_cast<float>(
          params.get<ofx::DoubleParam>(kComponentParams[c].name).getValueAtTime(time));
  return scales;
}

class GainWithMaskPlugin : public ofx::ImageEffectPlugin {
 public:
  static constexpr const char* kIdentifier = "org.openeffects.cpp.gainWithMask";

 protected:
  OfxStatus describe(ofx::ImageEffect& effect) override {
    effect.descriptor()
        .setLabel("C++ Gain with Mask")
        .setGrouping("OFX Example (C++)")
        // A filter has one input, so the mask is available only in the general context.
        .setSupportedContexts(
            {kOfxImageEffectContextFilter, kOfxImageEffectContextGeneral})
        .setSupportedPixelDepths({kOfxBitDepthByte, kOfxBitDepthShort, kOfxBitDepthFloat})
        .setRenderThreadSafety(kOfxImageEffectRenderFullySafe)
        .setHostFrameThreading(false);
    return kOfxStatOK;
  }

  OfxStatus describeInContext(ofx::ImageEffect& effect,
                              std::string_view context) override {
    for (const char* clip : {kSourceClip, kOfxImageEffectOutputClipName})
      effect.defineClip(clip).setSupportedComponents({kOfxImageComponentRGBA});
    if (context == kOfxImageEffectContextGeneral)
      effect.defineClip(kMaskClip)
          .setSupportedComponents({kOfxImageComponentAlpha})
          .setOptional(true)
          .setIsMask(true);

    ofx::ParamSet params = effect.params();
    defineScale(params, kScaleParam, "Scale", "Multiplies the whole image");

    params.defineGroup(kComponentsGroup).setLabel("Components");
    params.defineBoolean(kScaleComponentsParam)
        .setLabel("Scale Components")
        .setHint("Whether to scale each component separately too")
        .setDefaultValue(true)
        // It enables other parameters, and a parameter can't be enabled at some times and
        // not at others.
        .setAnimates(false)
        .setParent(kComponentsGroup);
    for (const auto& [name, label] : kComponentParams)
      defineScale(params, name, label,
                  "Multiplies the " + std::string(label) + " component")
          .setParent(kComponentsGroup);
    return kOfxStatOK;
  }

  // The host calls this for each new instance of the effect, and for each one that it
  // loads from a project, so the parameters may already have values that aren't the
  // defaults.
  OfxStatus createInstance(ofx::ImageEffect& effect) override {
    enableComponents(effect);
    return kOfxStatOK;
  }

  OfxStatus changedParam(ofx::ImageEffect& effect, const std::string& name,
                         const ofx::propsets::ActionInstanceChanged_InArgs&) override {
    if (name != kScaleComponentsParam)
      return kOfxStatReplyDefault;  // "I did nothing"
    enableComponents(effect);
    return kOfxStatOK;
  }

  OfxStatus isIdentity(ofx::ImageEffect& effect, ofx::ActionArgs& in,
                       ofx::ActionArgs& out) override {
    const OfxTime time =
        in.as<ofx::propsets::ImageEffectActionIsIdentity_InArgs>().time();
    if (scalesAt(effect, time) != Scales{1, 1, 1})
      return kOfxStatReplyDefault;
    out.as<ofx::propsets::ImageEffectActionIsIdentity_OutArgs>()
        .setName(kSourceClip)
        .setTime(time);
    return kOfxStatOK;
  }

  OfxStatus render(ofx::ImageEffect& effect, ofx::ActionArgs& args) override {
    const OfxTime time = args.as<ofx::propsets::ImageEffectActionRender_InArgs>().time();
    const ofx::Image dst = effect.clip(kOfxImageEffectOutputClipName).getImage(time);
    if (!dst)
      return kOfxStatFailed;
    switch (dst.depthEnum().value_or(PixelDepth::None)) {
      case PixelDepth::Byte:
        return scale<std::uint8_t>(effect, args, dst);
      case PixelDepth::Short:
        return scale<std::uint16_t>(effect, args, dst);
      case PixelDepth::Float:
        return scale<float>(effect, args, dst);
      default:
        return kOfxStatErrImageFormat;
    }
  }

 private:
  // Defines a scale parameter, and returns its properties so that the caller can set
  // more.
  static ofx::propsets::ParamDouble defineScale(ofx::ParamSet& params, const char* name,
                                                const char* label,
                                                const std::string& hint) {
    return params.defineDouble(name)
        .setLabel(label)
        .setHint(hint)
        .setDefaultValue(1)
        .setRange(0, 10)
        .setDisplayRange(0, 10)
        .setIncrement(0.1)
        .setDoubleType(kOfxParamDoubleTypeScale);
  }

  // Enables the component scales only if they have an effect.
  static void enableComponents(const ofx::ImageEffect& effect) {
    const ofx::ParamSet params = effect.params();
    const bool enabled = params.get<ofx::BooleanParam>(kScaleComponentsParam).getValue();
    for (const ComponentParam& param : kComponentParams)
      params.get<ofx::DoubleParam>(param.name).accessor().setEnabled(enabled);
  }

  template <class PIX>
  OfxStatus scale(ofx::ImageEffect& effect, ofx::ActionArgs& args,
                  const ofx::Image& dst) {
    const auto in = args.as<ofx::propsets::ImageEffectActionRender_InArgs>();
    const ofx::Image src = effect.clip(kSourceClip).getImage(in.time());
    if (!examples::matches(src, dst))
      return kOfxStatErrImageFormat;

    // Without a mask, the whole image is scaled. With one, nothing is scaled where the
    // mask is 0 or has no pixels, and the scale is partial where the mask is grey.
    ofx::Image mask;
    bool masked = false;
    if (effect.instance().contextEnum() == Context::General) {
      const ofx::Clip maskClip = effect.clip(kMaskClip);
      masked = maskClip.connected();
      if (masked)
        mask = maskClip.getImage(in.time());
    }

    const Scales scales = scalesAt(effect, in.time());
    // The images have different numbers of components, so each view gives its own type.
    const bool finished =
        ofx::PixelProcessor(suites(), effect)
            .forEachPixel(
                in.renderWindow(),
                [=](PIX* out, const PIX* source, const PIX* maskPixel) {
                  const float amount = !masked     ? 1.0f
                                       : maskPixel ? *maskPixel / examples::kWhite<PIX>
                                                   : 0.0f;
                  if (!source) {
                    std::fill_n(out, 4, PIX(0));
                    return;
                  }
                  for (int c = 0; c < 3; ++c)
                    out[c] = examples::toComponent<PIX>(source[c] *
                                                        (1 + (scales[c] - 1) * amount));
                  out[3] = source[3];
                },
                dst.pixels().as<PIX, 4>(), src.pixels().as<const PIX, 4>(),
                mask.pixels().as<const PIX, 1>());
    return finished ? kOfxStatOK : kOfxStatFailed;
  }
};

using Entry = ofx::PluginEntry<GainWithMaskPlugin>;

}  // namespace

int OfxGetNumberOfPlugins(void) { return Entry::numberOfPlugins(); }
OfxPlugin* OfxGetPlugin(int nth) { return Entry::get(nth); }
