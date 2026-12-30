// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

// A blend of two images, for Transition and Retimer.

#include <ofxImageEffect.h>

#include <cstdint>

#include "openfx/ofxEnums.h"
#include "openfx/plugin/ofxImage.h"
#include "openfx/plugin/ofxProcessing.h"
#include "pixelMath.h"

namespace examples {

// output = from + (to - from) * blend. A missing image, or the area outside an image, is
// transparent black. Returns false if the host asked the effect to stop.
//
// Colours have to be premultiplied while they are blended. Otherwise the colour of a
// transparent pixel, which nobody should see, would show in the result.
template <class PIX, int N>
bool blendPixels(const openfx::plugin::PixelProcessor& processor, const OfxRectI& window,
                 const openfx::plugin::Image& output, const openfx::plugin::Image& from,
                 const openfx::plugin::Image& to, float blend) {
  const bool multiplyFrom = N == 4 && isUnpremultiplied(from);
  const bool multiplyTo = N == 4 && isUnpremultiplied(to);
  const bool divideOutput = N == 4 && isUnpremultiplied(output);
  return processor.forEachPixel<PIX, N>(
      window,
      [=](PIX* out, const PIX* a, const PIX* b) {
        const auto opacity = [](const PIX* pixel) { return pixel[N - 1] / kWhite<PIX>; };
        // How much of each image's colour is in the result.
        const float fromAmount = !a             ? 0.0f
                                 : multiplyFrom ? (1 - blend) * opacity(a)
                                                : 1 - blend;
        const float toAmount = !b ? 0.0f : multiplyTo ? blend * opacity(b) : blend;
        const float alpha =
            (a ? a[N - 1] * (1 - blend) : 0.0f) + (b ? b[N - 1] * blend : 0.0f);
        const float divisor = divideOutput && alpha > 0 ? alpha / kWhite<PIX> : 1.0f;
        for (int c = 0; c < N - 1; ++c)
          out[c] = toComponent<PIX>(
              ((a ? a[c] * fromAmount : 0.0f) + (b ? b[c] * toAmount : 0.0f)) / divisor);
        out[N - 1] = toComponent<PIX>(alpha);
      },
      output.pixels(), from.pixels(), to.pixels());
}

// Blends RGBA or Alpha images of any depth, and returns the status for the Render action.
inline OfxStatus blendImages(const openfx::plugin::PixelProcessor& processor,
                             const OfxRectI& window, const openfx::plugin::Image& output,
                             const openfx::plugin::Image& from,
                             const openfx::plugin::Image& to, float blend) {
  using openfx::PixelDepth;
  if (!matches(from, output) || !matches(to, output))
    return kOfxStatErrImageFormat;

  const bool rgba = output.componentsEnum() == openfx::PixelComponents::RGBA;
  const auto run = [&](auto pixels) {
    return pixels(processor, window, output, from, to, blend) ? kOfxStatOK
                                                              : kOfxStatFailed;
  };
  switch (output.depthEnum().value_or(PixelDepth::None)) {
    case PixelDepth::Byte:
      return run(rgba ? blendPixels<std::uint8_t, 4> : blendPixels<std::uint8_t, 1>);
    case PixelDepth::Short:
      return run(rgba ? blendPixels<std::uint16_t, 4> : blendPixels<std::uint16_t, 1>);
    case PixelDepth::Float:
      return run(rgba ? blendPixels<float, 4> : blendPixels<float, 1>);
    default:
      return kOfxStatErrImageFormat;
  }
}

}  // namespace examples
