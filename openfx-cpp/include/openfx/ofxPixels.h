// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause
#pragma once

// The pixel vocabulary shared by plugins and hosts: bit depth and component
// layout, the kOfx* property values for each, and the arithmetic that follows
// from them (channel counts, byte sizes). This covers the CPU formats in the
// specification, and None, which a host gives a clip with nothing to show.
// YUV and custom component layouts are out of scope.

#include <ofxImageEffect.h>

#include <optional>
#include <string_view>

namespace openfx {

enum class PixelDepth { Byte, Short, Float, Half, None };
enum class PixelComponents { RGBA, RGB, Alpha, None };

constexpr const char* pixelDepthName(PixelDepth d) {
  switch (d) {
    case PixelDepth::Byte:
      return kOfxBitDepthByte;
    case PixelDepth::Short:
      return kOfxBitDepthShort;
    case PixelDepth::Float:
      return kOfxBitDepthFloat;
    case PixelDepth::Half:
      return kOfxBitDepthHalf;
    case PixelDepth::None:
      return kOfxBitDepthNone;
  }
  return kOfxBitDepthNone;
}

constexpr const char* pixelComponentsName(PixelComponents c) {
  switch (c) {
    case PixelComponents::RGBA:
      return kOfxImageComponentRGBA;
    case PixelComponents::RGB:
      return kOfxImageComponentRGB;
    case PixelComponents::Alpha:
      return kOfxImageComponentAlpha;
    case PixelComponents::None:
      return kOfxImageComponentNone;
  }
  return kOfxImageComponentNone;
}

// The enum for a property value, or nothing for a value the enum doesn't
// cover, such as a host's own components.
inline std::optional<PixelDepth> pixelDepthFromName(std::string_view name) {
  for (PixelDepth d : {PixelDepth::Byte, PixelDepth::Short, PixelDepth::Float,
                       PixelDepth::Half, PixelDepth::None})
    if (name == pixelDepthName(d))
      return d;
  return std::nullopt;
}

inline std::optional<PixelComponents> pixelComponentsFromName(std::string_view name) {
  for (PixelComponents c : {PixelComponents::RGBA, PixelComponents::RGB,
                            PixelComponents::Alpha, PixelComponents::None})
    if (name == pixelComponentsName(c))
      return c;
  return std::nullopt;
}

constexpr int channelCount(PixelComponents c) {
  switch (c) {
    case PixelComponents::RGBA:
      return 4;
    case PixelComponents::RGB:
      return 3;
    case PixelComponents::Alpha:
      return 1;
    case PixelComponents::None:
      return 0;
  }
  return 0;
}

constexpr int bytesPerChannel(PixelDepth d) {
  switch (d) {
    case PixelDepth::Byte:
      return 1;
    case PixelDepth::Short:
    case PixelDepth::Half:
      return 2;
    case PixelDepth::Float:
      return 4;
    case PixelDepth::None:
      return 0;
  }
  return 0;
}

constexpr int bytesPerPixel(PixelComponents c, PixelDepth d) {
  return channelCount(c) * bytesPerChannel(d);
}

}  // namespace openfx
