// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

// Plugin-side wrapper over an OfxImageEffectHandle: its properties, clips,
// parameters and image memory, plus a typed view of an action's argument
// property sets.
//
// Each wrapper takes its suites either from a SuiteContainer or as raw suite
// pointers. Either way it copies the pointers it needs, so a temporary
// SuiteContainer may be destroyed as soon as the wrapper is constructed.

#include <ofxCore.h>
#include <ofxImageEffect.h>

#include <cstddef>
#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "openfx/ofxExceptions.h"
#include "openfx/ofxMisc.h"
#include "openfx/ofxPropsAccess.h"
#include "openfx/ofxSuites.h"
#include "openfx/ofxVisibility.h"
#include "openfx/plugin/ofxClip.h"
#include "openfx/plugin/ofxParam.h"
#include "openfx/plugin/ofxPropSetAccessors.h"

OPENFX_HIDDEN_BEGIN

namespace openfx::plugin {

namespace detail {

inline const OfxImageEffectSuiteV1* requireEffectSuite(
    const OfxImageEffectSuiteV1* suite) {
  if (!suite)
    throw SuiteNotFoundException(kOfxStatErrMissingHostFeature, kOfxImageEffectSuite);
  return suite;
}

}  // namespace detail

// A block of image memory from the host, which is freed with imageMemoryFree
// when the ImageMemory is destroyed. The host may move the block while it is
// unlocked, so data() is valid only while the block is locked. lock() and
// unlock() bracket the block's use across actions, and the destructor unlocks
// a locked block before freeing it. An ImageMemory can adopt a block that C code
// allocated, and can give the handle back with release().
class ImageMemory {
 public:
  // Allocate a block with imageMemoryAlloc, and lock it.
  ImageMemory(OfxImageEffectHandle effect, size_t bytes, const SuiteContainer& suites)
      : ImageMemory(effect, bytes, suites.get<OfxImageEffectSuiteV1>()) {}
  ImageMemory(OfxImageEffectHandle effect, size_t bytes,
              const OfxImageEffectSuiteV1* effectSuite)
      : effectSuite_(detail::requireEffectSuite(effectSuite)), size_(bytes) {
    OfxStatus status = effectSuite_->imageMemoryAlloc(effect, bytes, &handle_);
    if (status != kOfxStatOK)
      throw OfxException(status, "imageMemoryAlloc");
    try {
      lock();
    } catch (...) {
      reset();
      throw;
    }
  }

  // Adopt a block that C code allocated with imageMemoryAlloc. From then on the
  // ImageMemory frees that block, even if this constructor throws. Set `locked`
  // if C code holds a lock on the block, and that lock passes to this
  // ImageMemory. data() then returns the block's address, which is found by
  // taking a lock nested inside the C code's lock and releasing it at once.
  // `bytes` is used only as the value size() returns.
  ImageMemory(OfxImageMemoryHandle memory, const OfxImageEffectSuiteV1* effectSuite,
              bool locked, size_t bytes = 0)
      : effectSuite_(effectSuite), handle_(memory), size_(bytes) {
    if (!locked)
      return;
    try {
      lock();
      OfxStatus status = effectSuite_->imageMemoryUnlock(handle_);
      if (status != kOfxStatOK)
        throw OfxException(status, "imageMemoryUnlock");
    } catch (...) {
      reset();
      throw;
    }
  }

  ~ImageMemory() { reset(); }

  ImageMemory(const ImageMemory&) = delete;
  ImageMemory& operator=(const ImageMemory&) = delete;

  ImageMemory(ImageMemory&& other) noexcept
      : effectSuite_(other.effectSuite_), handle_(std::exchange(other.handle_, nullptr)),
        data_(std::exchange(other.data_, nullptr)), size_(std::exchange(other.size_, 0)),
        locked_(std::exchange(other.locked_, false)) {}

  ImageMemory& operator=(ImageMemory&& other) noexcept {
    if (this != &other) {
      reset();
      effectSuite_ = other.effectSuite_;
      handle_ = std::exchange(other.handle_, nullptr);
      data_ = std::exchange(other.data_, nullptr);
      size_ = std::exchange(other.size_, 0);
      locked_ = std::exchange(other.locked_, false);
    }
    return *this;
  }

  // Lock the block, if this ImageMemory has not already, and return its address.
  void* lock() {
    if (!locked_) {
      void* data = nullptr;
      OfxStatus status = effectSuite_->imageMemoryLock(handle_, &data);
      if (status != kOfxStatOK)
        throw OfxException(status, "imageMemoryLock");
      data_ = data;
      locked_ = true;
    }
    return data_;
  }

  // Unlock the block, if this ImageMemory holds the lock, so the host may move
  // the block.
  void unlock() {
    if (!locked_)
      return;
    OfxStatus status = effectSuite_->imageMemoryUnlock(handle_);
    if (status != kOfxStatOK)
      throw OfxException(status, "imageMemoryUnlock");
    data_ = nullptr;
    locked_ = false;
  }

  bool isLocked() const noexcept { return locked_; }

  // The block's address, valid only while the block is locked, and null while
  // it is unlocked.
  void* data() const { return data_; }
  size_t size() const { return size_; }
  OfxImageMemoryHandle handle() const { return handle_; }

  template <class T>
  T* as() const {
    return static_cast<T*>(data_);
  }

  // Unlock and free the block now, leaving this ImageMemory empty.
  void reset() noexcept {
    if (handle_) {
      if (locked_)
        effectSuite_->imageMemoryUnlock(handle_);
      effectSuite_->imageMemoryFree(handle_);
    }
    handle_ = nullptr;
    data_ = nullptr;
    size_ = 0;
    locked_ = false;
  }

  // Hand the block to C code, leaving this ImageMemory empty. The C code must
  // then free the block with imageMemoryFree. If this ImageMemory held a lock
  // (see isLocked()), the lock passes to the C code along with the block.
  [[nodiscard]] OfxImageMemoryHandle release() noexcept {
    data_ = nullptr;
    size_ = 0;
    locked_ = false;
    return std::exchange(handle_, nullptr);
  }

 private:
  const OfxImageEffectSuiteV1* effectSuite_;
  OfxImageMemoryHandle handle_{};
  void* data_{};
  size_t size_;
  bool locked_{false};
};

// A typed view of an action's inArgs or outArgs property set:
//   ActionArgs in(inArgs, suites);
//   auto r = in.as<propsets::ImageEffectActionRender_InArgs>();
//   OfxTime t = r.time();
class ActionArgs {
 public:
  ActionArgs(OfxPropertySetHandle args, const SuiteContainer& suites)
      : props_(args, suites) {}
  ActionArgs(OfxPropertySetHandle args, const OfxPropertySuiteV1* propSuite)
      : props_(args, propSuite) {}

  template <class A>
  A as() const {
    return A(props_);
  }

  PropertyAccessor& props() { return props_; }
  const PropertyAccessor& props() const { return props_; }
  OfxPropertySetHandle handle() const { return props_.handle(); }
  bool empty() const { return props_.handle() == nullptr; }

 private:
  PropertyAccessor props_;
};

// The GetClipPreferences outArgs. These have the generated accessor's
// properties, plus the action's per-clip properties, whose names are built from
// the clip's name (see clipPrefComponentsProp()):
//   auto prefs = out.as<ClipPreferencesOutArgs>();
//   prefs.setClipComponents(kOfxImageEffectOutputClipName, kOfxImageComponentRGBA);
class ClipPreferencesOutArgs
    : public propsets::ImageEffectActionGetClipPreferences_OutArgs {
 public:
  using ImageEffectActionGetClipPreferences_OutArgs::
      ImageEffectActionGetClipPreferences_OutArgs;

  // The base's soft() would lose the per-clip setters.
  // NOLINTNEXTLINE(bugprone-derived-method-shadowing-base-method)
  [[nodiscard]] ClipPreferencesOutArgs soft() const {
    return ClipPreferencesOutArgs(props_.soft());
  }

  ClipPreferencesOutArgs& setClipComponents(std::string_view clip,
                                            const char* components) {
    props_.setRaw(clipPrefComponentsProp(clip).c_str(), components);
    return *this;
  }
  ClipPreferencesOutArgs& setClipDepth(std::string_view clip, const char* depth) {
    props_.setRaw(clipPrefDepthProp(clip).c_str(), depth);
    return *this;
  }
  ClipPreferencesOutArgs& setClipPAR(std::string_view clip, double pixelAspectRatio) {
    props_.setRaw(clipPrefPARProp(clip).c_str(), pixelAspectRatio);
    return *this;
  }
  // OFX 1.5: the colourspaces in which the plugin would like an input, best first.
  template <typename Container>
  ClipPreferencesOutArgs& setClipPreferredColourspaces(std::string_view clip,
                                                       const Container& colourspaces) {
    props_.setAllRaw(clipPrefColourspacesProp(clip).c_str(), colourspaces);
    return *this;
  }
  ClipPreferencesOutArgs& setClipPreferredColourspaces(
      std::string_view clip, std::initializer_list<const char*> colourspaces) {
    return setClipPreferredColourspaces<std::initializer_list<const char*>>(clip,
                                                                            colourspaces);
  }
};

// The GetRegionsOfInterest outArgs: for each input clip, the region that the
// plugin needs, in canonical coordinates, under a property named for the clip
// (see clipRoIProp()):
//   out.as<RegionsOfInterestOutArgs>().setClipRoI(kOfxImageEffectSimpleSourceClipName,
//                                                 region);
// The action has no other properties, so there is no generated accessor for
// its outArgs, and this class derives from the accessors' common base.
class RegionsOfInterestOutArgs
    : public propsets::PropertySetAccessor<RegionsOfInterestOutArgs> {
 public:
  using PropertySetAccessor::PropertySetAccessor;

  RegionsOfInterestOutArgs& setClipRoI(std::string_view clip, const OfxRectD& region) {
    const double values[] = {region.x1, region.y1, region.x2, region.y2};
    props_.setRawN(clipRoIProp(clip).c_str(), 4, values);
    return *this;
  }
};

// The GetFramesNeeded outArgs: for each input clip, the ranges of frames that
// the plugin needs, under a property named for the clip (see
// clipFrameRangeProp()):
//   out.as<FramesNeededOutArgs>().setClipFrameRanges(kOfxImageEffectSimpleSourceClipName,
//                                                    {{time - 1, time + 1}});
// Like RegionsOfInterestOutArgs, this derives from the accessors' common base.
class FramesNeededOutArgs : public propsets::PropertySetAccessor<FramesNeededOutArgs> {
 public:
  using PropertySetAccessor::PropertySetAccessor;

  template <typename Container>
  FramesNeededOutArgs& setClipFrameRanges(std::string_view clip,
                                          const Container& ranges) {
    std::vector<double> values;
    for (const OfxRangeD& range : ranges) {
      values.push_back(range.min);
      values.push_back(range.max);
    }
    props_.setAllRaw(clipFrameRangeProp(clip).c_str(), values);
    return *this;
  }
  FramesNeededOutArgs& setClipFrameRanges(std::string_view clip,
                                          std::initializer_list<OfxRangeD> ranges) {
    return setClipFrameRanges<std::initializer_list<OfxRangeD>>(clip, ranges);
  }
};

// Where a render runs, read from the in-args of the Render, BeginSequenceRender
// or EndSequenceRender action. A render runs on the CPU unless the host enabled
// a GPU API that the plugin declared support for. In that case each image's
// data() is that API's memory (an id<MTLBuffer>, a CUDA device pointer, a
// cl_mem), and queue is the host's command queue or stream:
//   const RenderDevice device = renderDevice(in);
//   if (device.api == RenderDevice::Api::Metal)
//     encode((__bridge id<MTLCommandQueue>)device.queue, ...);
// The enabling properties are optional, and a host that lacks one of them never
// enables that API, so the properties are read softly.
struct RenderDevice {
  enum class Api { Cpu, Metal, Cuda, OpenCL, OpenGL };
  Api api = Api::Cpu;
  // Metal's id<MTLCommandQueue>, OpenCL's cl_command_queue or CUDA's
  // cudaStream_t, or null for OpenGL and the CPU. A host gives a CUDA stream
  // only if both the host and the plugin support streams
  // (kOfxImageEffectPropCudaStreamSupported). Without a stream, the render must
  // finish its work before it returns.
  void* queue = nullptr;
};

inline RenderDevice renderDevice(const ActionArgs& in) {
  using Api = RenderDevice::Api;
  const PropertyAccessor props = in.props().soft();
  if (props.get<PropId::OfxImageEffectPropMetalEnabled>())
    return {Api::Metal, props.get<PropId::OfxImageEffectPropMetalCommandQueue>()};
  if (props.get<PropId::OfxImageEffectPropCudaEnabled>())
    return {Api::Cuda, props.get<PropId::OfxImageEffectPropCudaStream>()};
  if (props.get<PropId::OfxImageEffectPropOpenCLEnabled>())
    return {Api::OpenCL, props.get<PropId::OfxImageEffectPropOpenCLCommandQueue>()};
  if (props.get<PropId::OfxImageEffectPropOpenGLEnabled>())
    return {Api::OpenGL, nullptr};
  return {};
}

// An image effect descriptor or instance. The current action decides whether
// descriptor() or instance() applies.
class ImageEffect {
 public:
  ImageEffect(OfxImageEffectHandle effect, const SuiteContainer& suites)
      : ImageEffect(effect, suites.get<OfxImageEffectSuiteV1>(),
                    suites.get<OfxPropertySuiteV1>(), suites.get<OfxParameterSuiteV1>()) {
  }

  // The parameter suite is needed only by params().
  ImageEffect(OfxImageEffectHandle effect, const OfxImageEffectSuiteV1* effectSuite,
              const OfxPropertySuiteV1* propSuite,
              const OfxParameterSuiteV1* paramSuite = nullptr)
      : effectSuite_(detail::requireEffectSuite(effectSuite)), propSuite_(propSuite),
        paramSuite_(paramSuite), effect_(effect),
        props_(effect, effectSuite_, propSuite) {}

  OfxImageEffectHandle handle() const { return effect_; }
  PropertyAccessor& props() { return props_; }

  // The suites that this wrapper calls, for a plugin to call directly.
  const OfxImageEffectSuiteV1* effectSuite() const { return effectSuite_; }
  const OfxPropertySuiteV1* propertySuite() const { return propSuite_; }
  const OfxParameterSuiteV1* paramSuite() const { return paramSuite_; }

  propsets::EffectDescriptor descriptor() const {
    return propsets::EffectDescriptor(props_);
  }
  propsets::EffectInstance instance() const { return propsets::EffectInstance(props_); }

  // Fetch an existing clip by name, throwing ClipNotFoundException if the
  // lookup fails, as Clip's by-name constructor does.
  Clip clip(std::string_view name) const {
    return Clip(effect_, name, effectSuite_, propSuite_);
  }

  // The effect's parameter set.
  ParamSet params() const {
    return ParamSet(effect_, effectSuite_, paramSuite_, propSuite_);
  }

  // Define a clip in a describe-in-context action. If the host refuses, this
  // throws OfxException with the host's status, or with kOfxStatErrBadHandle if
  // the host returned kOfxStatOK without the clip's property set.
  propsets::ClipDescriptor defineClip(std::string_view name) {
    const std::string clipName(name);
    OfxPropertySetHandle propSet = nullptr;
    OfxStatus status = effectSuite_->clipDefine(effect_, clipName.c_str(), &propSet);
    if (status == kOfxStatOK && !propSet)
      status = kOfxStatErrBadHandle;
    if (status != kOfxStatOK)
      throw OfxException(status, "clipDefine " + clipName);
    return propsets::ClipDescriptor(propSet, propSuite_);
  }

  // True if the host wants this render abandoned.
  bool abort() const { return effectSuite_->abort(effect_) != 0; }

  // Allocate image memory owned by this effect.
  ImageMemory imageMemory(size_t bytes) const {
    return ImageMemory(effect_, bytes, effectSuite_);
  }

 private:
  const OfxImageEffectSuiteV1* effectSuite_;
  const OfxPropertySuiteV1* propSuite_;
  const OfxParameterSuiteV1* paramSuite_;
  OfxImageEffectHandle effect_;
  PropertyAccessor props_;
};

}  // namespace openfx::plugin

OPENFX_HIDDEN_END
