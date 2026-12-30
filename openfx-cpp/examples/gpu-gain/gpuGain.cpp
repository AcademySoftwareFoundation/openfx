// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

// GPU gain: multiplies the colours of a float RGBA image, on the CPU or with Metal,
// OpenCL or CUDA. It shows how a plugin declares the GPU APIs that it supports, how it
// finds out which one the host chose for a render, and how it falls back to the CPU. The
// kernels are in a file for each API. The gain-with-mask example is a
// similar effect for the CPU only.

#include <ofxGPURender.h>
#include <ofxImageEffect.h>

#include <array>
#include <string_view>

#include "../shared/pixelMath.h"
#include "gainKernels.h"
#include "openfx/ofxCoords.h"
#include "openfx/ofxEnums.h"
#include "openfx/plugin/ofxEffect.h"
#include "openfx/plugin/ofxPluginBase.h"
#include "openfx/plugin/ofxProcessing.h"

namespace ofx = openfx::plugin;
using openfx::PixelComponents;
using openfx::PixelDepth;

namespace {

constexpr const char* kSourceClip = kOfxImageEffectSimpleSourceClipName;
constexpr const char* kGainParam = "gain";

// What to multiply R, G, B and A by. Alpha's is always 1.
using Gain = std::array<float, 4>;

Gain gainAt(const ofx::ImageEffect& effect, OfxTime time) {
  const OfxRGBColourD gain =
      effect.params().get<ofx::RGBParam>(kGainParam).getValueAtTime(time);
  return {static_cast<float>(gain.r), static_cast<float>(gain.g),
          static_cast<float>(gain.b), 1};
}

// Whether each of the image's rows is a whole number of floats, as the kernels need.
bool hasWholeRows(const ofx::Image& image) {
  return !image || image.rowBytes() % static_cast<int>(sizeof(float)) == 0;
}

GainImage gainImage(const ofx::Image& image, const OfxRectI& window) {
  if (!image)
    return {};
  const OfxRectI bounds = image.bounds();
  return {window.x1 - bounds.x1, window.y1 - bounds.y1, bounds.x2 - bounds.x1,
          bounds.y2 - bounds.y1, image.rowBytes() / static_cast<int>(sizeof(float))};
}

// Renders with the GPU API that the host chose. An image's data() is then that API's kind
// of memory, not a pointer that the CPU can read.
bool gainOnGpu(const ofx::RenderDevice& device, const ofx::Image& src,
               const ofx::Image& dst, const OfxRectI& renderWindow, const Gain& gain) {
  const OfxRectI window = openfx::intersection(renderWindow, dst.bounds());
  if (openfx::isEmpty(window))
    return true;
  if (!hasWholeRows(src) || !hasWholeRows(dst))
    return false;
  const GainArgs args{window.x2 - window.x1,
                      window.y2 - window.y1,
                      {gain[0], gain[1], gain[2], gain[3]},
                      gainImage(src, window),
                      gainImage(dst, window)};
  [[maybe_unused]] void* const input = src ? src.data() : nullptr;
  [[maybe_unused]] void* const output = dst.data();
  switch (device.api) {
#ifdef __APPLE__
    case ofx::RenderDevice::Api::Metal:
      return gainOnMetal(device.queue, args, input, output);
#endif
#ifdef OFX_SUPPORTS_OPENCLRENDER
    case ofx::RenderDevice::Api::OpenCL:
      // OpenCL has two kinds of memory for images, and the host chooses which to use.
      if (void* const image = dst.openCLImage())
        return gainOnOpenCLImages(device.queue, args, src ? src.openCLImage() : nullptr,
                                  image);
      return gainOnOpenCLBuffers(device.queue, args, input, output);
#endif
#ifdef OFX_SUPPORTS_CUDARENDER
    case ofx::RenderDevice::Api::Cuda:
      return gainOnCuda(device.queue, args, input, output);
#endif
    default:
      return false;
  }
}

class GPUGainPlugin : public ofx::ImageEffectPlugin {
 public:
  static constexpr const char* kIdentifier = "org.openeffects.cpp.gpuGain";

 protected:
  OfxStatus describe(ofx::ImageEffect& effect) override {
    auto descriptor = effect.descriptor();
    descriptor.setLabel("C++ GPU Gain")
        .setGrouping("OFX Example (C++)")
        .setSupportedContexts(
            {kOfxImageEffectContextFilter, kOfxImageEffectContextGeneral})
        .setSupportedPixelDepths({kOfxBitDepthFloat})
        .setRenderThreadSafety(kOfxImageEffectRenderFullySafe)
        .setHostFrameThreading(false);

    // Declare only the APIs that this binary was built with. A host may not have these
    // properties, so set them through soft(), which ignores the ones that are missing.
    [[maybe_unused]] auto optional = descriptor.soft();
#ifdef __APPLE__
    optional.setMetalRenderSupported(true);
#endif
#ifdef OFX_SUPPORTS_OPENCLRENDER
    optional
        .setOpenCLRenderSupported(true)  // buffers
        .setOpenCLSupported(true);       // images
#endif
#ifdef OFX_SUPPORTS_CUDARENDER
    optional.setCudaRenderSupported(true).setCudaStreamSupported(true);
#endif
    return kOfxStatOK;
  }

  OfxStatus describeInContext(ofx::ImageEffect& effect, std::string_view) override {
    for (const char* clip : {kSourceClip, kOfxImageEffectOutputClipName})
      effect.defineClip(clip).setSupportedComponents({kOfxImageComponentRGBA});
    effect.params()
        .defineRGB(kGainParam)
        .setLabel("Gain")
        .setHint("Multiplies each colour of the image")
        .setDefaultValue({1, 1, 1})
        .setRange(0, 10)
        .setDisplayRange(0, 4);
    return kOfxStatOK;
  }

  OfxStatus isIdentity(ofx::ImageEffect& effect, ofx::ActionArgs& in,
                       ofx::ActionArgs& out) override {
    const OfxTime time =
        in.as<ofx::propsets::ImageEffectActionIsIdentity_InArgs>().time();
    if (gainAt(effect, time) != Gain{1, 1, 1, 1})
      return kOfxStatReplyDefault;
    out.as<ofx::propsets::ImageEffectActionIsIdentity_OutArgs>()
        .setName(kSourceClip)
        .setTime(time);
    return kOfxStatOK;
  }

  OfxStatus render(ofx::ImageEffect& effect, ofx::ActionArgs& args) override {
    const auto in = args.as<ofx::propsets::ImageEffectActionRender_InArgs>();
    const OfxTime time = in.time();
    const ofx::Image dst = effect.clip(kOfxImageEffectOutputClipName).getImage(time);
    if (!dst)
      return kOfxStatFailed;
    const ofx::Image src = effect.clip(kSourceClip).getImage(time);
    if (dst.depthEnum() != PixelDepth::Float ||
        dst.componentsEnum() != PixelComponents::RGBA || !examples::matches(src, dst))
      return kOfxStatErrImageFormat;

    const Gain gain = gainAt(effect, time);
    const ofx::RenderDevice device = ofx::renderDevice(args);
    if (device.api != ofx::RenderDevice::Api::Cpu)
      // After this status, the host can render the frame again on the CPU.
      return gainOnGpu(device, src, dst, in.renderWindow(), gain)
                 ? kOfxStatOK
                 : kOfxStatGPURenderFailed;

    const bool finished = ofx::PixelProcessor(suites(), effect)
                              .forEachPixel<float, 4>(
                                  in.renderWindow(),
                                  [gain](float* out, const float* source) {
                                    for (int c = 0; c < 4; ++c)
                                      out[c] = source ? source[c] * gain[c] : 0.0f;
                                  },
                                  dst.pixels(), src.pixels());
    return finished ? kOfxStatOK : kOfxStatFailed;
  }
};

using Entry = ofx::PluginEntry<GPUGainPlugin>;

}  // namespace

int OfxGetNumberOfPlugins(void) { return Entry::numberOfPlugins(); }
OfxPlugin* OfxGetPlugin(int nth) { return Entry::get(nth); }
