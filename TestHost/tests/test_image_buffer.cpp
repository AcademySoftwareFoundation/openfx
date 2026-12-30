// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

// The test host's pixel storage (ImageBuffer in Effect.h): pixels written and
// read back at each depth, in rows that start at any byte.

#include <array>
#include <cmath>
#include <cstddef>

#include "Effect.h"
#include "harness.h"

using testhost::Components;
using testhost::Depth;
using testhost::ImageBuffer;

// With an odd row padding, most rows start at an address that is not a
// multiple of the channel size. Each pixel still keeps its value, to within
// the precision of the depth.
TEST_CASE(pixels_keep_their_values_in_rows_that_start_at_any_byte) {
  const OfxRectI bounds{0, 0, 3, 4};
  for (const Depth depth : {Depth::Byte, Depth::Short, Depth::Float})
    for (const Components components : {Components::RGBA, Components::RGB})
      for (const int padding : {1, 3}) {
        auto image = ImageBuffer::create(bounds, components, depth, padding);
        auto value = [](int x, int y, int c) { return (x + 3 * y + 12 * c) / 51.f; };
        for (int y = bounds.y1; y < bounds.y2; ++y)
          for (int x = bounds.x1; x < bounds.x2; ++x)
            image->setPixel(
                x, y, {value(x, y, 0), value(x, y, 1), value(x, y, 2), value(x, y, 3)});
        const float tolerance = depth == Depth::Float ? 0.f : 0.5f / 255.f;
        const int channels = components == Components::RGBA ? 4 : 3;
        for (int y = bounds.y1; y < bounds.y2; ++y)
          for (int x = bounds.x1; x < bounds.x2; ++x) {
            const std::array<float, 4> p = image->pixel(x, y);
            for (int c = 0; c < channels; ++c)
              CHECK(std::fabs(p[static_cast<size_t>(c)] - value(x, y, c)) <= tolerance);
          }
      }
}
