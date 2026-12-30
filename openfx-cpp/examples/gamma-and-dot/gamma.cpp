// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

#include "gamma.h"

#include <ofxImageEffect.h>

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "../shared/pixelMath.h"
#include "openfx/ofxEnums.h"
#include "openfx/plugin/ofxEffect.h"
#include "openfx/plugin/ofxProcessing.h"

namespace ofx = openfx::plugin;
using openfx::PixelDepth;

namespace {

constexpr const char* kGammaParam = "gamma";

double gammaAt(const ofx::ImageEffect& effect, OfxTime time) {
  return effect.params().get<ofx::DoubleParam>(kGammaParam).getValueAtTime(time);
}

// Applies gamma to the colours of an RGBA image. Returns false if the host asked the
// effect to stop.
template <class PIX>
bool applyGamma(const ofx::PixelProcessor& processor, const OfxRectI& window,
                const ofx::Image& dst, const ofx::Image& src, double gamma) {
  return processor.forEachPixel<PIX, 4>(
      window,
      [exponent = static_cast<float>(1 / gamma),
       premultiplied = examples::isPremultiplied(src)](PIX* out, const PIX* source) {
        if (!source) {
          std::fill_n(out, 4, PIX(0));
          return;
        }
        // Gamma keeps black and white where they are, and moves what is between them. In
        // a premultiplied pixel, white is the value of alpha.
        const float white = premultiplied ? source[3] : examples::kWhite<PIX>;
        for (int c = 0; c < 3; ++c) {
          if (white <= 0) {
            out[c] = source[c];
            continue;
          }
          // A float image can have negative values, which have no power, so mirror the
          // curve around 0.
          const float value = source[c] / white;
          const float corrected =
              std::copysign(std::pow(std::abs(value), exponent), value);
          out[c] = examples::toComponent<PIX>(corrected * white);
        }
        out[3] = source[3];
      },
      dst.pixels(), src.pixels());
}

}  // namespace

OfxStatus GammaPlugin::describe(ImageEffect& effect) {
  effect.descriptor()
      .setLabel("C++ Gamma")
      .setGrouping("OFX Example (C++)")
      .setSupportedContexts({kOfxImageEffectContextFilter})
      .setSupportedPixelDepths({kOfxBitDepthByte, kOfxBitDepthShort, kOfxBitDepthFloat})
      .setRenderThreadSafety(kOfxImageEffectRenderFullySafe)
      .setHostFrameThreading(false);
  return kOfxStatOK;
}

OfxStatus GammaPlugin::describeInContext(ImageEffect& effect, std::string_view) {
  for (const char* clip :
       {kOfxImageEffectSimpleSourceClipName, kOfxImageEffectOutputClipName})
    effect.defineClip(clip).setSupportedComponents({kOfxImageComponentRGBA});
  effect.params()
      .defineDouble(kGammaParam)
      .setLabel("Gamma")
      .setHint("Above 1 brightens the midtones, and below 1 darkens them")
      .setDefaultValue(1)
      .setRange(0.01, 100)  // render() divides by it, so it can't be 0
      .setDisplayRange(0.2, 5)
      .setIncrement(0.05);
  return kOfxStatOK;
}

OfxStatus GammaPlugin::isIdentity(ImageEffect& effect, ActionArgs& in, ActionArgs& out) {
  const OfxTime time = in.as<ofx::propsets::ImageEffectActionIsIdentity_InArgs>().time();
  if (gammaAt(effect, time) != 1)
    return kOfxStatReplyDefault;
  out.as<ofx::propsets::ImageEffectActionIsIdentity_OutArgs>()
      .setName(kOfxImageEffectSimpleSourceClipName)
      .setTime(time);
  return kOfxStatOK;
}

OfxStatus GammaPlugin::render(ImageEffect& effect, ActionArgs& args) {
  const auto in = args.as<ofx::propsets::ImageEffectActionRender_InArgs>();
  const OfxTime time = in.time();
  const ofx::Image dst = effect.clip(kOfxImageEffectOutputClipName).getImage(time);
  if (!dst)
    return kOfxStatFailed;
  const ofx::Image src = effect.clip(kOfxImageEffectSimpleSourceClipName).getImage(time);
  if (!examples::matches(src, dst))
    return kOfxStatErrImageFormat;

  const auto run = [&](auto pixels) {
    return pixels(ofx::PixelProcessor(suites(), effect), in.renderWindow(), dst, src,
                  gammaAt(effect, time))
               ? kOfxStatOK
               : kOfxStatFailed;
  };
  switch (dst.depthEnum().value_or(PixelDepth::None)) {
    case PixelDepth::Byte:
      return run(applyGamma<std::uint8_t>);
    case PixelDepth::Short:
      return run(applyGamma<std::uint16_t>);
    case PixelDepth::Float:
      return run(applyGamma<float>);
    default:
      return kOfxStatErrImageFormat;
  }
}
