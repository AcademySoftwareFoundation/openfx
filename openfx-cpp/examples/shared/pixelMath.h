// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

// The few things that every example here needs to render integer and float images with
// the same code. Copy it into your own plugin if it's useful.

#include <algorithm>
#include <limits>
#include <type_traits>

#include "openfx/ofxEnums.h"
#include "openfx/plugin/ofxImage.h"

namespace examples {

// The component value that represents white, or full opacity: 1 in a float image, and
// the largest value in an integer one.
template <class PIX>
inline constexpr float kWhite =
    std::is_floating_point_v<PIX> ? 1.0f : float(std::numeric_limits<PIX>::max());

// A calculated value as a component. An integer is rounded and clamped. A float is
// neither, since values below 0 and above 1 are valid in a float image.
template <class PIX>
PIX toComponent(float value) {
  if constexpr (std::is_floating_point_v<PIX>)
    return value;
  else
    return static_cast<PIX>(std::clamp(value, 0.0f, kWhite<PIX>) + 0.5f);
}

// Whether an input image has the same depth and components as the output, so that one
// kernel can read and write both. A missing input is fine: it has no pixels.
inline bool matches(const openfx::plugin::Image& input,
                    const openfx::plugin::Image& output) {
  return !input || (input.depthEnum() == output.depthEnum() &&
                    input.componentsEnum() == output.componentsEnum());
}

// Whether an image's colours are already multiplied by its alpha. If so, the brightest
// that a colour can be is alpha, not white.
inline bool isPremultiplied(const openfx::plugin::Image& image) {
  return image && image.accessor().soft().preMultiplicationEnum() ==
                      openfx::PreMultiplication::PreMultiplied;
}

// Whether an image's colours have still to be multiplied by its alpha.
inline bool isUnpremultiplied(const openfx::plugin::Image& image) {
  return image && image.accessor().soft().preMultiplicationEnum() ==
                      openfx::PreMultiplication::UnPreMultiplied;
}

}  // namespace examples
