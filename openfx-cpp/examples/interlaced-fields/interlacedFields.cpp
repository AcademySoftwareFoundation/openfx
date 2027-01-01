// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

// Interlaced fields: shows how a host renders interlaced video. A frame of interlaced
// video holds two fields, taken half a frame apart: the lower field is lines 0, 2, 4...
// and the upper field is lines 1, 3, 5... This filter copies its source, and turns red up
// to white in the lower field and blue in the upper one. Video that isn't interlaced is
// unchanged.

#include <ofxImageEffect.h>

#include <algorithm>
#include <cstdint>
#include <string_view>

#include "../shared/pixelMath.h"
#include "openfx/ofxEnums.h"
#include "openfx/ofxLog.h"
#include "openfx/plugin/ofxEffect.h"
#include "openfx/plugin/ofxPluginBase.h"
#include "openfx/plugin/ofxProcessing.h"

namespace ofx = openfx::plugin;
using openfx::Field;
using openfx::PixelDepth;

namespace {

class InterlacedFieldsPlugin : public ofx::ImageEffectPlugin {
 public:
  static constexpr const char* kIdentifier = "org.openeffects.cpp.interlacedFields";

 protected:
  OfxStatus describe(ofx::ImageEffect& effect) override {
    effect.descriptor()
        .setLabel("C++ Interlaced Fields")
        .setGrouping("OFX Example (C++)")
        .setSupportedContexts({kOfxImageEffectContextFilter})
        .setSupportedPixelDepths({kOfxBitDepthByte, kOfxBitDepthShort, kOfxBitDepthFloat})
        .setRenderThreadSafety(kOfxImageEffectRenderFullySafe)
        .setHostFrameThreading(false)
        // Render the two fields separately even when nothing is animated, since this
        // effect treats them differently. This is the default.
        .setFieldRenderTwiceAlways(true);
    return kOfxStatOK;
  }

  // An image of one field is by default as high as the frame, with each line repeated.
  // Both clips here ask for just the field's own lines, in an image of half the height.
  OfxStatus describeInContext(ofx::ImageEffect& effect, std::string_view) override {
    effect.defineClip(kOfxImageEffectSimpleSourceClipName)
        .setSupportedComponents({kOfxImageComponentRGBA})
        .setFieldExtraction(kOfxImageFieldSingle);
    effect.defineClip(kOfxImageEffectOutputClipName)
        .setSupportedComponents({kOfxImageComponentRGBA})
        .setFieldExtraction(kOfxImageFieldSingle);
    return kOfxStatOK;
  }

  OfxStatus render(ofx::ImageEffect& effect, ofx::ActionArgs& args) override {
    const OfxTime time = args.as<ofx::propsets::ImageEffectActionRender_InArgs>().time();
    const ofx::Image dst = effect.clip(kOfxImageEffectOutputClipName).getImage(time);
    if (!dst)
      return kOfxStatFailed;
    switch (dst.depthEnum().value_or(PixelDepth::None)) {
      case PixelDepth::Byte:
        return markField<std::uint8_t>(effect, args, dst);
      case PixelDepth::Short:
        return markField<std::uint16_t>(effect, args, dst);
      case PixelDepth::Float:
        return markField<float>(effect, args, dst);
      default:
        return kOfxStatErrImageFormat;
    }
  }

 private:
  template <class PIX>
  OfxStatus markField(ofx::ImageEffect& effect, ofx::ActionArgs& args,
                      const ofx::Image& dst) {
    const auto in = args.as<ofx::propsets::ImageEffectActionRender_InArgs>();
    const ofx::Image src =
        effect.clip(kOfxImageEffectSimpleSourceClipName).getImage(in.time());
    if (!examples::matches(src, dst))
      return kOfxStatErrImageFormat;

    // None or Both if the host is rendering a whole frame.
    const Field field = in.fieldToRenderEnum().value_or(Field::None);
    const int marked = field == Field::Lower ? 0 : field == Field::Upper ? 2 : -1;
    openfx::Logger::debug("rendering at time {}, marking component {}", in.time(),
                          marked);

    const bool finished = ofx::PixelProcessor(suites(), effect)
                              .forEachPixel<PIX, 4>(
                                  in.renderWindow(),
                                  [marked](PIX* out, const PIX* source) {
                                    for (int c = 0; c < 4; ++c)
                                      out[c] = source ? source[c] : PIX(0);
                                    if (marked >= 0)
                                      out[marked] = PIX(examples::kWhite<PIX>);
                                  },
                                  dst.pixels(), src.pixels());
    return finished ? kOfxStatOK : kOfxStatFailed;
  }
};

using Entry = ofx::PluginEntry<InterlacedFieldsPlugin>;

}  // namespace

int OfxGetNumberOfPlugins(void) { return Entry::numberOfPlugins(); }
OfxPlugin* OfxGetPlugin(int nth) { return Entry::get(nth); }
