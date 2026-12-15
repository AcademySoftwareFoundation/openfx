// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include <ofxCore.h>
#include <ofxImageEffect.h>

#include <memory>  // For std::unique_ptr
#include <optional>
#include <string>
#include <string_view>

#include "openfx/ofxExceptions.h"
#include "openfx/ofxPixels.h"
#include "openfx/ofxPropsAccess.h"
#include "openfx/ofxVisibility.h"
#include "openfx/plugin/ofxImage.h"
#include "openfx/plugin/ofxPropSetAccessors.h"

OPENFX_HIDDEN_BEGIN

namespace openfx::plugin {

class Clip {
 private:
  const OfxImageEffectSuiteV1* effectSuite_{};
  const OfxPropertySuiteV1* propertySuite_{};
  OfxImageClipHandle clip_{};
  OfxPropertySetHandle clipPropSet_{};  // The clip property set handle
  std::unique_ptr<PropertyAccessor>
      clipProps_;  // Accessor: use a pointer to defer construction

  // The clip's properties. An empty Clip has none, and reading one is a bug in
  // the plugin, so it throws rather than dereferencing null.
  PropertyAccessor& acc() const {
    if (!clipProps_)
      throw ClipNotFoundException(kOfxStatErrBadHandle,
                                  "empty Clip: there is no clip to read");
    return *clipProps_;
  }

  // Look up the clip by name with clipGetHandle. If the host returns kOfxStatOK
  // without a clip or its property set, the clip was not found either, and the
  // lookup must not report success.
  void lookUp(OfxImageEffectHandle effect, std::string_view clipName) {
    const std::string name(clipName);
    OfxStatus status =
        effectSuite_->clipGetHandle(effect, name.c_str(), &clip_, &clipPropSet_);
    if (status == kOfxStatOK && (!clip_ || !clipPropSet_))
      status = kOfxStatErrBadHandle;
    if (status != kOfxStatOK)
      throw ClipNotFoundException(status, name);
    clipProps_ = std::make_unique<PropertyAccessor>(clipPropSet_, propertySuite_);
  }

 public:
  // Wrap a clip handle the caller already has, and look up its property set
  // with clipGetPropertySet. If that call fails, this throws
  // ClipNotFoundException with the host's status. A null clip, or a clip with
  // no property set, gives an empty Clip.
  Clip(OfxImageClipHandle clip, const OfxImageEffectSuiteV1* effectSuite,
       const OfxPropertySuiteV1* propSuite)
      : effectSuite_(effectSuite), propertySuite_(propSuite), clip_(clip) {
    if (clip != nullptr) {
      OfxStatus status = effectSuite_->clipGetPropertySet(clip, &clipPropSet_);
      if (status != kOfxStatOK)
        throw ClipNotFoundException(status, "clipGetPropertySet");
      if (clipPropSet_) {
        clipProps_ = std::make_unique<PropertyAccessor>(clipPropSet_, propSuite);
      }
    }
  }

  // Look up one of the effect's clips by name with clipGetHandle. If the lookup
  // fails, this throws ClipNotFoundException with the host's status, or with
  // kOfxStatErrBadHandle if the host returned kOfxStatOK without the clip or
  // its property set.
  Clip(OfxImageEffectHandle effect, std::string_view clipName,
       const OfxImageEffectSuiteV1* effectSuite, const OfxPropertySuiteV1* propSuite)
      : effectSuite_(effectSuite), propertySuite_(propSuite) {
    lookUp(effect, clipName);
  }

  // The same, but taking the suites from a container. Throws
  // SuiteNotFoundException if the container lacks either suite.
  Clip(OfxImageEffectHandle effect, std::string_view clipName,
       const SuiteContainer& suites) {
    effectSuite_ = suites.get<OfxImageEffectSuiteV1>();
    propertySuite_ = suites.get<OfxPropertySuiteV1>();
    if (!effectSuite_ || !propertySuite_)
      throw SuiteNotFoundException(
          kOfxStatErrMissingHostFeature,
          effectSuite_ ? kOfxPropertySuite : kOfxImageEffectSuite);
    lookUp(effect, clipName);
  }

  // Default constructor: empty clip
  Clip() = default;

  // The clip handle and its property-set handle are not owned by Clip, so
  // there is nothing to release here.
  ~Clip() = default;

  // Disable copying
  Clip(const Clip&) = delete;
  Clip& operator=(const Clip&) = delete;

  // Enable moving. A move copies the handles, which are not owned, and takes
  // the property accessor, so a moved-from Clip is empty and must not be read.
  Clip(Clip&&) = default;
  Clip& operator=(Clip&&) = default;

  // Get an image from the clip at this time. If the clip has no image at that
  // time, this returns an empty Image, to be treated as transparent black.
  Image getImage(OfxTime time, const OfxRectD* rect = nullptr) const {
    return Image(clip_, time, effectSuite_, propertySuite_, rect);
  }

  // Get an image from the clip at this time, for a specific region
  Image getImage(OfxTime time, const OfxRectD& region) const {
    return getImage(time, &region);
  }

  // The clip's region of definition at this time, in canonical coordinates.
  // Throws OfxException with the host's status if the host can't give it.
  OfxRectD regionOfDefinition(OfxTime time) const {
    OfxRectD rod{};
    if (OfxStatus status = effectSuite_->clipGetRegionOfDefinition(clip_, time, &rod);
        status != kOfxStatOK)
      throw OfxException(status, "clipGetRegionOfDefinition");
    return rod;
  }

  // Get the clip handle
  OfxImageClipHandle handle() const { return clip_; }

  // Get the clip's property-set handle
  OfxPropertySetHandle propertySetHandle() const { return clipPropSet_; }

  // Convenience getters for the clip's properties
  CStringView name() const { return propsets::ClipInstance(acc()).name(); }
  bool connected() const { return propsets::ClipInstance(acc()).connected(); }
  CStringView pixelDepth() const { return propsets::ClipInstance(acc()).pixelDepth(); }
  CStringView components() const { return propsets::ClipInstance(acc()).components(); }
  // The depth and components, as negotiated and as they were before the
  // host mapped them, as enums. Compare these rather than the strings, because
  // the plugin's next suite call may end a host's string. A clip with no input
  // may have PixelComponents::None. Empty for a value that the enums don't
  // cover, such as a host's own components, so two different values of that
  // kind compare equal here; compare the strings to tell them apart.
  std::optional<PixelDepth> depthEnum() const { return accessor().depthEnum(); }
  std::optional<PixelComponents> componentsEnum() const {
    return accessor().componentsEnum();
  }
  std::optional<PixelDepth> unmappedDepthEnum() const {
    return accessor().unmappedDepthEnum();
  }
  std::optional<PixelComponents> unmappedComponentsEnum() const {
    return accessor().unmappedComponentsEnum();
  }
  CStringView preMultiplication() const {
    return propsets::ClipInstance(acc()).preMultiplication();
  }
  double frameRate() const { return propsets::ClipInstance(acc()).frameRate(); }
  // The frames the clip has (kOfxImageEffectPropFrameRange), as min and max.
  OfxRangeD frameRange() const { return accessor().frameRange(); }
  double pixelAspectRatio() const {
    return propsets::ClipInstance(acc()).pixelAspectRatio();
  }
  CStringView fieldOrder() const { return propsets::ClipInstance(acc()).fieldOrder(); }
  std::optional<Field> fieldOrderEnum() const { return accessor().fieldOrderEnum(); }
  bool isMask() const { return propsets::ClipInstance(acc()).isMask(); }
  bool optional() const { return propsets::ClipInstance(acc()).optional(); }

  // Typed accessor for this clip's properties.
  propsets::ClipInstance accessor() const { return propsets::ClipInstance(acc()); }

  // Accessor for PropertyAccessor. Like every getter here, this throws
  // ClipNotFoundException on an empty Clip.
  PropertyAccessor& props() { return acc(); }
  const PropertyAccessor& props() const { return acc(); }

  // Explicit conversions to the handle types
  explicit operator OfxPropertySetHandle() const { return clipPropSet_; }
  explicit operator OfxImageClipHandle() const { return clip_; }

  // A Clip is empty when it has no properties to read through: default
  // constructed, moved from, or built on a clip that has no property set.
  bool empty() const { return clipProps_ == nullptr; }
  explicit operator bool() const { return !empty(); }
};

}  // namespace openfx::plugin

OPENFX_HIDDEN_END
