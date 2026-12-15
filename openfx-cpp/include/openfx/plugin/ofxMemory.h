// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

// Plugin-side RAII wrapper over OfxMemorySuiteV1. For image-sized buffers a
// host may prefer the image memory in openfx/plugin/ofxEffect.h.

#include <ofxCore.h>
#include <ofxImageEffect.h>
#include <ofxMemory.h>

#include <cstddef>
#include <utility>

#include "openfx/ofxExceptions.h"
#include "openfx/ofxSuites.h"
#include "openfx/ofxVisibility.h"

OPENFX_HIDDEN_BEGIN

namespace openfx::plugin {

// A block from the host's memory suite, which is freed with memoryFree when the
// Memory is destroyed. A Memory can adopt a block that C code allocated, and can
// give the block back with release().
class Memory {
 public:
  // Allocate a block with memoryAlloc. `owner` associates the block with an
  // effect instance, and may be null.
  Memory(size_t bytes, const SuiteContainer& suites, OfxImageEffectHandle owner = nullptr)
      : memorySuite_(suites.get<OfxMemorySuiteV1>()), size_(bytes) {
    if (!memorySuite_)
      throw SuiteNotFoundException(kOfxStatErrMissingHostFeature, kOfxMemorySuite);
    OfxStatus status = memorySuite_->memoryAlloc(owner, bytes, &data_);
    if (status != kOfxStatOK)
      throw OfxException(status, "memoryAlloc");
  }

  // Adopt a block that C code allocated with memoryAlloc. From then on the
  // Memory frees that block. `bytes` is used only as the value size() returns.
  Memory(void* data, size_t bytes, const OfxMemorySuiteV1* memorySuite) noexcept
      : memorySuite_(memorySuite), data_(data), size_(bytes) {}

  ~Memory() { reset(); }

  Memory(const Memory&) = delete;
  Memory& operator=(const Memory&) = delete;

  Memory(Memory&& other) noexcept
      : memorySuite_(other.memorySuite_), data_(std::exchange(other.data_, nullptr)),
        size_(std::exchange(other.size_, 0)) {}

  Memory& operator=(Memory&& other) noexcept {
    if (this != &other) {
      reset();
      memorySuite_ = other.memorySuite_;
      data_ = std::exchange(other.data_, nullptr);
      size_ = std::exchange(other.size_, 0);
    }
    return *this;
  }

  void* data() const { return data_; }
  size_t size() const { return size_; }

  template <class T>
  T* as() const {
    return static_cast<T*>(data_);
  }

  // Free the block now, leaving this Memory empty.
  void reset() noexcept {
    if (data_)
      memorySuite_->memoryFree(data_);
    data_ = nullptr;
    size_ = 0;
  }

  // Hand the block to C code, leaving this Memory empty. The C code must then
  // free the block with memoryFree.
  [[nodiscard]] void* release() noexcept {
    size_ = 0;
    return std::exchange(data_, nullptr);
  }

 private:
  const OfxMemorySuiteV1* memorySuite_;
  void* data_{};
  size_t size_;
};

}  // namespace openfx::plugin

OPENFX_HIDDEN_END
