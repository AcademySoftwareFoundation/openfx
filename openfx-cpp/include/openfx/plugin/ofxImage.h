// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include <ofxCore.h>
#include <ofxImageEffect.h>

#include <memory>  // For std::unique_ptr
#include <optional>
#include <utility>

#include "openfx/ofxExceptions.h"
#include "openfx/ofxMisc.h"
#include "openfx/ofxPixels.h"
#include "openfx/ofxPropsAccess.h"
#include "openfx/ofxVisibility.h"
#include "openfx/plugin/ofxPropSetAccessors.h"

OPENFX_HIDDEN_BEGIN

namespace openfx::plugin {

// An image from a clip, which is released with clipReleaseImage when the Image
// is destroyed. An Image can adopt an image that C code fetched, and can give
// the handle back to C code with release(). For a non-owning view of an image
// handle, use propsets::Image(handle, propertySuite).
class Image {
 private:
  const OfxImageEffectSuiteV1* effectSuite_{};
  OfxPropertySetHandle image_{};  // the image's handle, which is its property set
  std::unique_ptr<PropertyAccessor> imageProps_;  // Use a pointer to defer construction

  // The image's properties. An empty Image has none, and reading one is a bug
  // in the plugin, so it throws rather than dereferencing null.
  PropertyAccessor& acc() const {
    if (!imageProps_)
      throw ImageNotFoundException(kOfxStatErrBadHandle,
                                   "empty Image: there is no image to read; test "
                                   "`if (image)` first");
    return *imageProps_;
  }

  // Return the image from clipGetImage, or null if clipGetImage returns
  // kOfxStatFailed. The specification defines that status as "the image does
  // not exist in the clip at the indicated time and/or region", not as a failure.
  static OfxPropertySetHandle fetch(const OfxImageEffectSuiteV1* effectSuite,
                                    OfxImageClipHandle clip, OfxTime time,
                                    const OfxRectD* rect) {
    if (clip == nullptr)
      throw ImageNotFoundException(kOfxStatErrBadHandle, "null clip");
    OfxPropertySetHandle image = nullptr;
    OfxStatus status = effectSuite->clipGetImage(clip, time, rect, &image);
    if (status == kOfxStatFailed)
      return nullptr;
    if (status != kOfxStatOK)
      throw ImageNotFoundException(status, "clipGetImage");
    return image;
  }

 public:
  // Fetch an image from a clip with clipGetImage. The Image is empty if the
  // clip has no image at that time or over that region, and the plugin then
  // carries on as if the image were transparent black. Any other failure
  // throws ImageNotFoundException with the host's status, or with
  // kOfxStatErrBadHandle for a null clip.
  Image(OfxImageClipHandle clip, OfxTime time, const OfxImageEffectSuiteV1* effectSuite,
        const OfxPropertySuiteV1* propSuite, const OfxRectD* rect = nullptr)
      : Image(fetch(effectSuite, clip, time, rect), effectSuite, propSuite) {}

  // Adopt an image that C code fetched with clipGetImage. From then on the Image
  // releases that image, even if this constructor throws for want of a
  // property suite.
  Image(OfxPropertySetHandle image, const OfxImageEffectSuiteV1* effectSuite,
        const OfxPropertySuiteV1* propSuite)
      : effectSuite_(effectSuite), image_(image) {
    try {
      if (image_)
        imageProps_ = std::make_unique<PropertyAccessor>(image_, propSuite);
    } catch (...) {
      reset();
      throw;
    }
  }

  // Default constructor: empty image
  Image() = default;

  ~Image() { reset(); }

  // Disable copying
  Image(const Image&) = delete;
  Image& operator=(const Image&) = delete;

  // Enable moving. A moved-from Image has released nothing and holds nothing,
  // so it is empty and must not be read.
  Image(Image&& other) noexcept
      : effectSuite_(other.effectSuite_), image_(std::exchange(other.image_, nullptr)),
        imageProps_(std::move(other.imageProps_)) {}

  Image& operator=(Image&& other) noexcept {
    if (this != &other) {
      reset();
      effectSuite_ = other.effectSuite_;
      image_ = std::exchange(other.image_, nullptr);
      imageProps_ = std::move(other.imageProps_);
    }
    return *this;
  }

  // Release the image now, leaving this Image empty.
  void reset() noexcept {
    if (image_)
      effectSuite_->clipReleaseImage(std::exchange(image_, nullptr));
    imageProps_.reset();
  }

  // Hand the image to C code, leaving this Image empty. The C code must then
  // release the image with clipReleaseImage.
  [[nodiscard]] OfxPropertySetHandle release() noexcept {
    imageProps_.reset();
    return std::exchange(image_, nullptr);
  }

  // The image's pixels: CPU memory, or the memory of the GPU API that
  // renderDevice() reports, such as an id<MTLBuffer> or an OpenCL buffer's
  // cl_mem. Null for an OpenCL image, which has openCLImage() instead.
  void* data() const { return accessor().soft().data(); }

  // The cl_mem of an image that the host passes as an OpenCL image, or null.
  // A plugin that supports both OpenCL buffers and OpenCL images tells them
  // apart by this.
  void* openCLImage() const { return accessor().soft().openCLImage(); }

  // Get the image's bounds
  OfxRectI bounds() const { return propsets::Image(acc()).bounds(); }

  // The bytes from the start of one row to the start of the next, negative for
  // a CPU image stored top down. 0 for an OpenCL image, which has no rows in
  // memory.
  int rowBytes() const { return accessor().soft().rowBytes(); }

  // Convenience getters for the remaining image properties
  CStringView pixelDepth() const { return propsets::Image(acc()).pixelDepth(); }
  CStringView components() const { return propsets::Image(acc()).components(); }
  // The depth and components as enums. Compare these rather than the strings
  // above, because the plugin's next suite call may end a host's string. Empty
  // for a value that the enums don't cover, such as a host's own components,
  // so two different values of that kind compare equal here; compare the
  // strings to tell them apart.
  std::optional<PixelDepth> depthEnum() const {
    return propsets::Image(acc()).depthEnum();
  }
  std::optional<PixelComponents> componentsEnum() const {
    return propsets::Image(acc()).componentsEnum();
  }
  CStringView field() const { return propsets::Image(acc()).field(); }
  std::optional<Field> fieldEnum() const { return propsets::Image(acc()).fieldEnum(); }
  CStringView preMultiplication() const {
    return propsets::Image(acc()).preMultiplication();
  }
  CStringView uniqueIdentifier() const {
    return propsets::Image(acc()).uniqueIdentifier();
  }
  double pixelAspectRatio() const { return propsets::Image(acc()).pixelAspectRatio(); }

  OfxRectI regionOfDefinition() const {
    return propsets::Image(acc()).regionOfDefinition();
  }

  OfxPointD renderScale() const { return propsets::Image(acc()).renderScale(); }

  // Typed accessor for this image's properties.
  propsets::Image accessor() const { return propsets::Image(acc()); }

  // The image's pixels, with the properties that address them read now, so
  // that render code makes no further suite calls for them. An empty Image, or
  // one whose depth or components PixelDepth and PixelComponents don't cover,
  // gives an empty view, which has no pixels.
  PixelView pixels() const {
    if (!imageProps_)
      return {};
    const propsets::Image props = accessor();
    void* const data = props.soft().data();
    const OfxRectI bounds = props.bounds();
    const int rowBytes = props.soft().rowBytes();
    const std::optional<PixelComponents> components = props.componentsEnum();
    const std::optional<PixelDepth> depth = props.depthEnum();
    if (!components || !depth)
      return {};
    return {data, bounds, rowBytes, *components, *depth};
  }

  // Get the PropertyAccessor. Like every getter here, this throws
  // ImageNotFoundException on an empty Image.
  PropertyAccessor& props() { return acc(); }
  const PropertyAccessor& props() const { return acc(); }

  // Get the underlying handle
  OfxPropertySetHandle handle() const { return image_; }

  // Explicit conversion to the handle type
  explicit operator OfxPropertySetHandle() const { return image_; }

  bool empty() const { return image_ == nullptr; }
  explicit operator bool() const { return image_ != nullptr; }
};

}  // namespace openfx::plugin

OPENFX_HIDDEN_END
