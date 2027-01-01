// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

// Invert: a filter with no parameters, that turns each colour into its opposite. If you
// are new to OpenFX, read this example first; the others explain only what they add.
//
// A host sends a plugin "actions", and ImageEffectPlugin calls a virtual function for
// each one. This plugin needs three: describe() and describeInContext() say what the
// plugin is and what it needs, and render() makes an image.

#include <ofxImageEffect.h>

#include <algorithm>
#include <cstdint>
#include <string_view>

#include "../shared/pixelMath.h"
#include "openfx/ofxEnums.h"
#include "openfx/plugin/ofxEffect.h"
#include "openfx/plugin/ofxPluginBase.h"
#include "openfx/plugin/ofxProcessing.h"

// An alias rather than `using namespace`, so that names such as Image can't clash with
// the plugin's own.
namespace ofx = openfx::plugin;
using openfx::PixelComponents;
using openfx::PixelDepth;

namespace {

class InvertPlugin : public ofx::ImageEffectPlugin {
 public:
  // Projects are saved with this identifier, so it must be unique and never change.
  static constexpr const char* kIdentifier = "org.openeffects.cpp.invert";
  // The version is 1.0 if you leave these out. Raise the minor version for each release.
  // A new major version is for a change that would break old projects: if the old version
  // is still installed, they keep using it.
  static constexpr unsigned kVersionMajor = 1;
  static constexpr unsigned kVersionMinor = 0;

 protected:
  // Sets the plugin's properties. Every property has a default, so set only the ones that
  // need another value.
  OfxStatus describe(ofx::ImageEffect& effect) override {
    effect.descriptor()
        .setLabel("C++ Invert")
        .setGrouping("OFX Example (C++)")
        // A context is a way that a host can use an effect. A filter has one input.
        // Others are the generator, which needs none, and the general context, for
        // anything.
        .setSupportedContexts({kOfxImageEffectContextFilter})
        .setSupportedPixelDepths({kOfxBitDepthByte, kOfxBitDepthShort, kOfxBitDepthFloat})
        // render() keeps no data between calls, so the host may call it from several
        // threads at once, even for the same instance.
        .setRenderThreadSafety(kOfxImageEffectRenderFullySafe)
        // render() divides its work among threads itself, so the host doesn't need to
        // split a frame into windows and render them in parallel.
        .setHostFrameThreading(false);
    // For interlaced video, the host by default renders each field separately, and gives
    // the plugin the source image for that field. So an effect that treats every pixel
    // the same way needs to do nothing about fields.
    return kOfxStatOK;
  }

  // Defines the clips, which are the effect's inputs and its output, and the parameters
  // if there are any. The host calls this once for each context.
  OfxStatus describeInContext(ofx::ImageEffect& effect, std::string_view) override {
    // The specification sets the names of a filter's clips: "Source" and "Output".
    for (const char* clip :
         {kOfxImageEffectSimpleSourceClipName, kOfxImageEffectOutputClipName})
      effect.defineClip(clip).setSupportedComponents(
          {kOfxImageComponentRGBA, kOfxImageComponentAlpha});
    return kOfxStatOK;
  }

  // Renders one window of the output, at one time. The output image's format chooses the
  // code that does it.
  OfxStatus render(ofx::ImageEffect& effect, ofx::ActionArgs& args) override {
    const OfxTime time = args.as<ofx::propsets::ImageEffectActionRender_InArgs>().time();
    const ofx::Image dst = effect.clip(kOfxImageEffectOutputClipName).getImage(time);
    if (!dst)
      return kOfxStatFailed;

    const bool rgba = dst.componentsEnum() == PixelComponents::RGBA;
    switch (dst.depthEnum().value_or(PixelDepth::None)) {
      case PixelDepth::Byte:
        return rgba ? invert<std::uint8_t, 4>(effect, args, dst)
                    : invert<std::uint8_t, 1>(effect, args, dst);
      case PixelDepth::Short:
        return rgba ? invert<std::uint16_t, 4>(effect, args, dst)
                    : invert<std::uint16_t, 1>(effect, args, dst);
      case PixelDepth::Float:
        return rgba ? invert<float, 4>(effect, args, dst)
                    : invert<float, 1>(effect, args, dst);
      default:
        return kOfxStatErrImageFormat;
    }
  }

 private:
  // Inverts an image of N components of type PIX: the colours of an RGBA image, or the
  // one component of an Alpha image.
  template <class PIX, int N>
  OfxStatus invert(ofx::ImageEffect& effect, ofx::ActionArgs& args,
                   const ofx::Image& dst) {
    const auto in = args.as<ofx::propsets::ImageEffectActionRender_InArgs>();
    // An Image releases itself. It is empty if the clip has no image at this time.
    const ofx::Image src =
        effect.clip(kOfxImageEffectSimpleSourceClipName).getImage(in.time());
    if (!examples::matches(src, dst))
      return kOfxStatErrImageFormat;

    const bool premultiplied = N == 4 && examples::isPremultiplied(src);
    // This runs on the host's threads, once for each pixel, and is false if the host
    // asked the render to stop. The pointers are to the pixel's first component in each
    // image.
    const bool finished =
        ofx::PixelProcessor(suites(), effect)
            .forEachPixel<PIX, N>(
                in.renderWindow(),
                [=](PIX* out, const PIX* source) {
                  if (!source) {  // outside the source image
                    std::fill_n(out, N, PIX(0));
                    return;
                  }
                  const float white =
                      premultiplied ? source[N - 1] : examples::kWhite<PIX>;
                  for (int c = 0; c < std::min(N, 3); ++c)
                    out[c] = examples::toComponent<PIX>(white - source[c]);
                  if constexpr (N == 4)
                    out[3] = source[3];
                },
                dst.pixels(), src.pixels());
    return finished ? kOfxStatOK : kOfxStatFailed;
  }
};

using Entry = ofx::PluginEntry<InvertPlugin>;

}  // namespace

// The two functions that a host looks for in a plugin binary.
int OfxGetNumberOfPlugins(void) { return Entry::numberOfPlugins(); }
OfxPlugin* OfxGetPlugin(int nth) { return Entry::get(nth); }
