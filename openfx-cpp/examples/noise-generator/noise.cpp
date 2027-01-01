// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

// Noise: a generator, which makes an image without any input. It shows how to define a
// parameter, how to say where the output has pixels and what format it has, and how to
// render the same frame whichever way the host splits it up.

#include <ofxImageEffect.h>

#include <cmath>
#include <cstdint>
#include <string_view>

#include "../shared/pixelMath.h"
#include "openfx/ofxEnums.h"
#include "openfx/plugin/ofxEffect.h"
#include "openfx/plugin/ofxPluginBase.h"
#include "openfx/plugin/ofxProcessing.h"

namespace ofx = openfx::plugin;
using openfx::PixelDepth;

namespace {

constexpr const char* kLevelParam = "level";

// Mixes the bits of v thoroughly (the splitmix64 finaliser).
std::uint64_t hash64(std::uint64_t v) {
  v += 0x9e3779b97f4a7c15ULL;
  v = (v ^ (v >> 30)) * 0xbf58476d1ce4e5b9ULL;
  v = (v ^ (v >> 27)) * 0x94d049bb133111ebULL;
  return v ^ (v >> 31);
}

class NoisePlugin : public ofx::ImageEffectPlugin {
 public:
  static constexpr const char* kIdentifier = "org.openeffects.cpp.noise";

 protected:
  OfxStatus describe(ofx::ImageEffect& effect) override {
    effect.descriptor()
        .setLabel("C++ Noise")
        .setGrouping("OFX Example (C++)")
        // Some hosts offer generators only in the general context.
        .setSupportedContexts(
            {kOfxImageEffectContextGenerator, kOfxImageEffectContextGeneral})
        .setSupportedPixelDepths({kOfxBitDepthByte, kOfxBitDepthShort, kOfxBitDepthFloat})
        .setRenderThreadSafety(kOfxImageEffectRenderFullySafe)
        .setHostFrameThreading(false);
    return kOfxStatOK;
  }

  OfxStatus describeInContext(ofx::ImageEffect& effect, std::string_view) override {
    effect.defineClip(kOfxImageEffectOutputClipName)
        .setSupportedComponents({kOfxImageComponentRGBA});

    // The name identifies the parameter in saved projects, so don't change it later. The
    // label is what the user sees.
    effect.params()
        .defineDouble(kLevelParam)
        .setLabel("Level")
        .setHint("The brightness of the brightest noise")
        .setDefaultValue(0.2)
        .setRange(0, 10)        // what the user can type
        .setDisplayRange(0, 1)  // what the slider covers
        .setIncrement(0.01);
    return kOfxStatOK;
  }

  // Describes the images that the effect will make. With no input to take a format from,
  // a generator should say which components it renders.
  OfxStatus getClipPreferences(ofx::ImageEffect&, ofx::ActionArgs& out) override {
    out.as<ofx::ClipPreferencesOutArgs>()
        .setClipComponents(kOfxImageEffectOutputClipName, kOfxImageComponentRGBA)
        .setPreMultiplication(kOfxImageOpaque)
        // Every frame is different, even if no parameter is animated.
        .setFrameVarying(true);
    return kOfxStatOK;
  }

  // The region of definition is the area in which the effect has pixels. Noise has them
  // everywhere, and the host renders as much as it needs.
  OfxStatus getRegionOfDefinition(ofx::ImageEffect&, ofx::ActionArgs&,
                                  ofx::ActionArgs& out) override {
    out.as<ofx::propsets::ImageEffectActionGetRegionOfDefinition_OutArgs>()
        .setRegionOfDefinition({kOfxFlagInfiniteMin, kOfxFlagInfiniteMin,
                                kOfxFlagInfiniteMax, kOfxFlagInfiniteMax});
    return kOfxStatOK;
  }

  OfxStatus render(ofx::ImageEffect& effect, ofx::ActionArgs& args) override {
    const OfxTime time = args.as<ofx::propsets::ImageEffectActionRender_InArgs>().time();
    const ofx::Image dst = effect.clip(kOfxImageEffectOutputClipName).getImage(time);
    if (!dst)
      return kOfxStatFailed;
    switch (dst.depthEnum().value_or(PixelDepth::None)) {
      case PixelDepth::Byte:
        return makeNoise<std::uint8_t>(effect, args, dst);
      case PixelDepth::Short:
        return makeNoise<std::uint16_t>(effect, args, dst);
      case PixelDepth::Float:
        return makeNoise<float>(effect, args, dst);
      default:
        return kOfxStatErrImageFormat;
    }
  }

 private:
  template <class PIX>
  OfxStatus makeNoise(ofx::ImageEffect& effect, ofx::ActionArgs& args,
                      const ofx::Image& dst) {
    const auto in = args.as<ofx::propsets::ImageEffectActionRender_InArgs>();
    // Always read a parameter at the time of the render, in case it is animated.
    const double level =
        effect.params().get<ofx::DoubleParam>(kLevelParam).getValueAtTime(in.time());
    const float brightest = static_cast<float>(level) * examples::kWhite<PIX>;

    // A host may render a frame in pieces, in any order and on any thread, so a random
    // number generator would give a different image each time. Instead, each value is a
    // hash of its position and the time. The time is doubled because the two fields of an
    // interlaced frame are half a frame apart.
    const std::uint64_t seed = hash64(
        static_cast<std::uint64_t>(static_cast<std::int64_t>(std::floor(in.time() * 2))));

    const bool finished =
        ofx::PixelProcessor(suites(), effect)
            .forEachPixel<PIX, 4>(
                in.renderWindow(),
                [=](int x, int y, PIX* out) {
                  const std::uint64_t row = hash64(seed ^ static_cast<std::uint32_t>(y));
                  const std::uint64_t pixel = hash64(row ^ static_cast<std::uint32_t>(x));
                  for (int c = 0; c < 3; ++c) {
                    // The top 24 bits, which a float holds exactly, as a number in [0,
                    // 1).
                    const float random =
                        static_cast<float>(hash64(pixel + c) >> 40) / 16777216.0f;
                    out[c] = examples::toComponent<PIX>(random * brightest);
                  }
                  out[3] = PIX(examples::kWhite<PIX>);
                },
                dst.pixels());
    return finished ? kOfxStatOK : kOfxStatFailed;
  }
};

using Entry = ofx::PluginEntry<NoisePlugin>;

}  // namespace

int OfxGetNumberOfPlugins(void) { return Entry::numberOfPlugins(); }
OfxPlugin* OfxGetPlugin(int nth) { return Entry::get(nth); }
