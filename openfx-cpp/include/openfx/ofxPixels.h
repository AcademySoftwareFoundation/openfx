// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause
#pragma once

// The pixel vocabulary shared by plugins and hosts: bit depth and component
// layout, the kOfx* property values for each, the arithmetic that follows
// from them (channel counts, byte sizes), and views that address the pixels
// of an image in CPU memory. This covers the CPU formats in the
// specification, and None, which a host gives a clip with nothing to show.
// YUV and custom component layouts are out of scope.

#include <ofxImageEffect.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>

#include "openfx/ofxExceptions.h"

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

// The pixels of an image in CPU memory, with the channels of a pixel of type
// PIX, N to a pixel. PIX is const for an image that is only read. A typed view
// comes from PixelView::as<PIX, N>(), which checks that the image holds such
// pixels. It addresses the pixels as an OFX image lays them out: row 0, at
// data, is the bottom row of the bounds (y1), and each row starts rowBytes
// after the one below, a distance that may be negative or include padding.
// An empty view has no pixels, as for a clip with no image.
template <class PIX, int N>
class TypedPixelView {
 public:
  using Channel = PIX;
  static constexpr int kChannels = N;

  TypedPixelView() = default;
  TypedPixelView(PIX* data, const OfxRectI& bounds, std::ptrdiff_t rowBytes)
      : data_(data), bounds_(bounds), rowBytes_(rowBytes) {}

  PIX* data() const { return data_; }
  const OfxRectI& bounds() const { return bounds_; }
  std::ptrdiff_t rowBytes() const { return rowBytes_; }
  bool empty() const { return data_ == nullptr; }
  explicit operator bool() const { return !empty(); }

  // True if every row starts at an address aligned for PIX. A host may pad its
  // rows by any number of bytes, and if it pads them by a number that isn't a
  // multiple of PIX's alignment, the pointers below are misaligned and must be
  // read and written with std::memcpy. PixelProcessor handles such rows itself.
  bool aligned() const {
    return reinterpret_cast<std::uintptr_t>(data_) % alignof(PIX) == 0 &&
           rowBytes_ % static_cast<std::ptrdiff_t>(alignof(PIX)) == 0;
  }

  bool contains(int x, int y) const {
    return data_ && x >= bounds_.x1 && x < bounds_.x2 && y >= bounds_.y1 &&
           y < bounds_.y2;
  }

  // The first channel of pixel (x, y), or null outside the bounds, as Support's
  // Image::getPixelAddress.
  PIX* at(int x, int y) const { return contains(x, y) ? pixel(x, y) : nullptr; }

  // The first channel of pixel (x, y), with no bounds check: (x, y) must be
  // inside the bounds.
  PIX* pixel(int x, int y) const {
    return row(y) + static_cast<std::ptrdiff_t>(x - bounds_.x1) * N;
  }

  // The first channel of pixel (x1, y), with no bounds check: y must be inside
  // the bounds.
  PIX* row(int y) const {
    using Byte = std::conditional_t<std::is_const_v<PIX>, const std::byte, std::byte>;
    return reinterpret_cast<PIX*>(reinterpret_cast<Byte*>(data_) +
                                  static_cast<std::ptrdiff_t>(y - bounds_.y1) *
                                      rowBytes_);
  }

 private:
  PIX* data_ = nullptr;
  OfxRectI bounds_{0, 0, 0, 0};
  std::ptrdiff_t rowBytes_ = 0;
};

// The pixels of an image in CPU memory, with the image's properties read once,
// so that render code, and render threads in particular, make no suite calls
// to address them. Get one from Image::pixels(), or build one from the
// properties. An empty view has no pixels: at() returns null everywhere, as
// Support does for a clip with no image.
class PixelView {
 public:
  PixelView() = default;
  PixelView(void* data, const OfxRectI& bounds, int rowBytes, PixelComponents components,
            PixelDepth depth)
      : data_(data), bounds_(bounds), rowBytes_(rowBytes),
        pixelBytes_(bytesPerPixel(components, depth)), components_(components),
        depth_(depth) {}
  // For a layout that PixelComponents and PixelDepth don't cover, such as a
  // host's own components.
  PixelView(void* data, const OfxRectI& bounds, int rowBytes, int pixelBytes)
      : data_(data), bounds_(bounds), rowBytes_(rowBytes), pixelBytes_(pixelBytes) {}

  void* data() const { return data_; }
  const OfxRectI& bounds() const { return bounds_; }
  int rowBytes() const { return rowBytes_; }
  int pixelBytes() const { return pixelBytes_; }
  // Empty if the view was built from a pixel size rather than a format.
  std::optional<PixelComponents> components() const { return components_; }
  std::optional<PixelDepth> depth() const { return depth_; }

  bool empty() const { return data_ == nullptr || pixelBytes_ == 0; }
  explicit operator bool() const { return !empty(); }

  bool contains(int x, int y) const {
    return !empty() && x >= bounds_.x1 && x < bounds_.x2 && y >= bounds_.y1 &&
           y < bounds_.y2;
  }

  // The address of pixel (x, y), or null outside the bounds, as Support's
  // Image::getPixelAddress: at(x, y) for a void*, at<float>(x, y) for the first
  // channel of a float pixel.
  template <class PIX = void>
  PIX* at(int x, int y) const {
    if (!contains(x, y))
      return nullptr;
    return reinterpret_cast<PIX*>(
        static_cast<std::byte*>(data_) +
        static_cast<std::ptrdiff_t>(y - bounds_.y1) * rowBytes_ +
        static_cast<std::ptrdiff_t>(x - bounds_.x1) * pixelBytes_);
  }

  // The same pixels as N channels of type PIX: as<float, 4>() for float RGBA,
  // as<const unsigned char, 1>() for a byte alpha image that is only read. An
  // empty view gives an empty typed view. Throws OfxException with
  // kOfxStatErrImageFormat if a pixel isn't N PIX in size.
  template <class PIX, int N>
  TypedPixelView<PIX, N> as() const {
    static_assert(N > 0, "a pixel has at least one channel");
    if (data_ == nullptr)
      return {};
    using Plain = std::remove_cv_t<PIX>;
    if (pixelBytes_ != static_cast<int>(sizeof(Plain)) * N)
      throw OfxException(kOfxStatErrImageFormat,
                         "pixels of " + std::to_string(pixelBytes_) +
                             " bytes viewed as " + std::to_string(N) + " channels of " +
                             std::to_string(sizeof(Plain)) + " bytes");
    return {static_cast<PIX*>(data_), bounds_, rowBytes_};
  }

 private:
  void* data_ = nullptr;
  OfxRectI bounds_{0, 0, 0, 0};
  int rowBytes_ = 0;
  int pixelBytes_ = 0;
  std::optional<PixelComponents> components_;
  std::optional<PixelDepth> depth_;
};

}  // namespace openfx
