// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

// Per-pixel and per-row processing of a render window, over a destination image
// and any number of source images, on the host's threads or with another
// executor (see ofxMultiThread.h). This does the same job as Support's
// ImageProcessor, but you don't need to write a class for each kernel:
//
//   const PixelView dst = dstImage.pixels(), src = srcImage.pixels();
//   PixelProcessor(suites(), effect).forEachPixel<float, 4>(
//       window,
//       [=](float* out, const float* in) {
//         for (int c = 0; c < 4; ++c) out[c] = in ? in[c] * gain : 0.0f;
//       },
//       dst, src);
//
// The kernel is a template parameter, so the compiler can inline it into the loop over
// each row. The loop advances a pointer into each image by a constant number of
// channels, with no bounds checks, so the compiler can vectorize it.
//
// Capture the kernel's parameters by value ([=]). Each thread runs a copy of the
// kernel, so the kernel can't be mutable. Capture a large table by reference, so that
// copying the kernel is cheap.

#include <ofxCore.h>
#include <ofxImageEffect.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstring>
#include <functional>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "openfx/ofxPixels.h"
#include "openfx/ofxSuites.h"
#include "openfx/plugin/ofxEffect.h"
#include "openfx/plugin/ofxMultiThread.h"

namespace openfx::plugin {

namespace detail {

template <class T>
struct IsTypedPixelView : std::false_type {};
template <class PIX, int N>
struct IsTypedPixelView<TypedPixelView<PIX, N>> : std::true_type {};

// The x range of row y that a view covers, clipped to [x1, x2), or an empty
// range if the view has no pixels there.
template <class View>
std::pair<int, int> coverage(const View& view, int y, int x1, int x2) {
  const OfxRectI& b = view.bounds();
  if (view.empty() || y < b.y1 || y >= b.y2)
    return {x1, x1};
  const int lo = std::clamp(b.x1, x1, x2);
  const int hi = std::clamp(b.x2, x1, x2);
  return lo < hi ? std::pair<int, int>{lo, hi} : std::pair<int, int>{x1, x1};
}

// Splits the part of row y within [x1, x2) into runs of pixels in which each source has
// either every pixel or none, and calls run(x, y, n, d, s...) for each run [x, x + n).
// d and each s point to pixel x in their images, and s is null if that source has no
// pixels in the run. The destination must cover all of [x1, x2).
template <class Run, class Dst, class... Srcs>
void forEachRunOfRow(int y, int x1, int x2, const Run& run, const Dst& dst,
                     const Srcs&... srcs) {
  constexpr std::size_t K = sizeof...(Srcs);
  const std::array<std::pair<int, int>, K> cover{coverage(srcs, y, x1, x2)...};
  const auto call = [&](int x, int n) {
    std::size_t i = 0;
    [[maybe_unused]] const auto src = [&](const auto& view) {
      const std::pair<int, int>& c = cover[i++];
      return c.first <= x && x + n <= c.second ? view.pixel(x, y) : nullptr;
    };
    // A braced list, so that the sources are visited in order.
    std::tuple<typename Dst::Channel*, typename Srcs::Channel*...> pointers{
        dst.pixel(x, y), src(srcs)...};
    std::apply([&](auto*... p) { run(x, y, n, p...); }, pointers);
  };

  bool whole = true;
  for (const std::pair<int, int>& c : cover)
    whole = whole && c.first == x1 && c.second == x2;
  if (whole) {
    call(x1, x2 - x1);
    return;
  }

  // The edges of the sources' coverage split the row into runs.
  std::array<int, 2 * K + 2> edges{};
  std::size_t count = 0;
  edges[count++] = x1;
  edges[count++] = x2;
  for (const std::pair<int, int>& c : cover)
    if (c.first < c.second) {
      edges[count++] = c.first;
      edges[count++] = c.second;
    }
  std::sort(edges.begin(), edges.begin() + static_cast<std::ptrdiff_t>(count));
  for (std::size_t e = 0; e + 1 < count; ++e)
    if (edges[e] < edges[e + 1])
      call(edges[e], edges[e + 1] - edges[e]);
}

// An aligned copy of the part of an image within a window. It is used if a host's row
// bytes leave rows misaligned for the image's channels, for example because of an odd
// amount of padding.
template <class View>
class AlignedCopy {
 public:
  AlignedCopy(const View& view, const OfxRectI& window) {
    if (view.empty())
      return;
    const OfxRectI& b = view.bounds();
    bounds_ = {std::max(window.x1, b.x1), std::max(window.y1, b.y1),
               std::min(window.x2, b.x2), std::min(window.y2, b.y2)};
    if (bounds_.x1 >= bounds_.x2 || bounds_.y1 >= bounds_.y2)
      return;
    rowBytes_ = static_cast<std::ptrdiff_t>(bounds_.x2 - bounds_.x1) * View::kChannels *
                static_cast<std::ptrdiff_t>(sizeof(Plain));
    pixels_.resize(static_cast<std::size_t>(rowBytes_) / sizeof(Plain) *
                   static_cast<std::size_t>(bounds_.y2 - bounds_.y1));
    for (int y = bounds_.y1; y < bounds_.y2; ++y)
      std::memcpy(row(y), static_cast<const void*>(view.pixel(bounds_.x1, y)),
                  static_cast<std::size_t>(rowBytes_));
  }

  View view() {
    return pixels_.empty() ? View() : View(pixels_.data(), bounds_, rowBytes_);
  }

  // Puts the copy back in the image it was made from.
  void putBack(const View& view) {
    for (int y = bounds_.y1; y < bounds_.y2 && !pixels_.empty(); ++y)
      std::memcpy(static_cast<void*>(view.pixel(bounds_.x1, y)), row(y),
                  static_cast<std::size_t>(rowBytes_));
  }

 private:
  using Plain = std::remove_const_t<typename View::Channel>;

  std::byte* row(int y) {
    return reinterpret_cast<std::byte*>(pixels_.data()) + (y - bounds_.y1) * rowBytes_;
  }

  std::vector<Plain> pixels_;
  OfxRectI bounds_{};
  std::ptrdiff_t rowBytes_ = 0;
};

// Pixel i of a run in an image of N channels, or a constant null for an image
// absent from the run, which the compiler folds into the kernel.
template <bool Present, int N, class P>
P* step(P* p, std::ptrdiff_t i) {
  if constexpr (Present)
    return p + i * N;
  else
    return nullptr;
}

// The loop over one run, compiled once for each Mask of the sources present. It uses a
// copy of the kernel, because the compiler then knows that writing pixels can't change
// the kernel's captures. It can keep them in registers and vectorize more of the loop.
template <unsigned Mask, int DN, int... SN, class Op, class D, std::size_t... I,
          class... S>
void pixelLoop(const Op& op, int x, int y, std::ptrdiff_t n, D* d,
               std::index_sequence<I...>, S*... s) {
  const Op kernel = op;
  if constexpr (std::is_invocable_v<const Op&, D*, S*...>) {
    for (std::ptrdiff_t i = 0; i < n; ++i)
      kernel(d + i * DN, step<((Mask >> I) & 1u) != 0, SN>(s, i)...);
  } else {
    static_assert(std::is_invocable_v<const Op&, int, int, D*, S*...>,
                  "the kernel takes a pointer to each image's pixel, after the "
                  "pixel's x and y if it needs them, and can't be mutable");
    for (std::ptrdiff_t i = 0; i < n; ++i)
      kernel(x + static_cast<int>(i), y, d + i * DN,
             step<((Mask >> I) & 1u) != 0, SN>(s, i)...);
  }
}

// Calls f(std::integral_constant<unsigned, mask>{}) for a run-time mask below
// the sequence's length.
template <class F, unsigned... M>
void withMask(unsigned mask, F& f, std::integer_sequence<unsigned, M...>) {
  (void)((mask == M ? (f(std::integral_constant<unsigned, M>{}), true) : false) || ...);
}

// A reference to a band, band(index, count), as an executor set with
// PixelProcessor::setExecutor() gets it. It costs an indirect call per band,
// not per row or pixel, and is valid until the executor returns.
class BandRef {
 public:
  template <class Band,
            class = std::enable_if_t<!std::is_same_v<std::decay_t<Band>, BandRef>>>
  BandRef(Band&& band) noexcept
      : band_(&band), call_([](const void* b, unsigned index, unsigned count) {
          (*static_cast<const std::remove_reference_t<Band>*>(b))(index, count);
        }) {}

  void operator()(unsigned index, unsigned count) const { call_(band_, index, count); }

 private:
  const void* band_;
  void (*call_)(const void*, unsigned, unsigned);
};

}  // namespace detail

// Runs a kernel over the pixels of a render window. The rows are split among threads as
// in multiThreadRows(): one band per thread, or chunks. The first image is the
// destination, which the kernel writes, and the rest are sources, which it reads.
//
// - The window is clipped to the destination's bounds.
// - If a source has no pixel at some position, its pointer there is null, as with
//   Support's getPixelAddress. A missing image (an empty view) has no pixels at all.
// - Each row is split into runs in which every source is either present or missing for
//   the whole run. Each run has a separate loop, so testing a pointer for null adds no
//   cost per pixel.
// - If a host pads rows so that they are misaligned for the channels, the processor
//   uses aligned copies of the images.
//
// If you pass an ImageEffect, the processor checks for abort before each row. If the
// host asks the effect to stop, forEachPixel() and forEachRow() return false.
//
// The bands run on the host's threads, unless you call setExecutor() to use
// another executor, such as InlineExecutor or the plugin's own thread pool.
class PixelProcessor {
 public:
  // Runs on the calling thread, with no abort checks.
  PixelProcessor() = default;
  // Runs on the host's threads, through the multithread suite in `suites`,
  // which must outlive the processor.
  explicit PixelProcessor(const SuiteContainer& suites) : suites_(&suites) {}
  // The same, and checks once per row whether the host wants `effect` to abort.
  PixelProcessor(const SuiteContainer& suites, const ImageEffect& effect)
      : suites_(&suites), effectSuite_(effect.effectSuite()), effect_(effect.handle()) {}

  // The maximum number of threads. 1 runs on the calling thread, which is best
  // for a small window or a very simple kernel. 0, the default, means one per
  // CPU.
  PixelProcessor& setMaxThreads(unsigned n) {
    split_.maxThreads = n;
    return *this;
  }
  // The approximate minimum number of pixels for each thread (see rowBandCount()).
  PixelProcessor& setMinPixelsPerThread(unsigned n) {
    split_.minPixelsPerThread = n;
    return *this;
  }
  // The number of rows that each thread takes at a time, for a kernel whose cost varies
  // from row to row. 0, the default, gives each thread one contiguous band, for a kernel
  // that costs about the same on every row (see RowSplit).
  PixelProcessor& setRowsPerChunk(unsigned n) {
    split_.rowsPerChunk = n;
    return *this;
  }
  // Runs the bands with `exec`, a copy of which the processor keeps, instead
  // of the host's multithread suite. `exec` is an executor as multiThreadRows()
  // takes, called with a band of type detail::BandRef. The band count still
  // comes from the host's CPU count, so a processor made without suites runs a
  // single band, on the calling thread.
  template <class Executor>
  PixelProcessor& setExecutor(Executor exec) {
    executor_ = std::move(exec);
    return *this;
  }

  // Calls op(dst, src...) for each pixel of the window, where each argument
  // points to the pixel's first channel in its image, or op(x, y, dst, src...)
  // if the kernel takes the pixel's coordinates too. Every image has N channels
  // of type PIX, and the source pointers are const. Returns false if the host
  // asked the effect to abort. Throws OfxException with kOfxStatErrImageFormat
  // if an image's pixels are not N PIX in size (see PixelView::as()).
  template <class PIX, int N, class Op, class... Sources>
  [[nodiscard]] bool forEachPixel(const OfxRectI& window, Op&& op, const PixelView& dst,
                                  const Sources&... srcs) const {
    static_assert((std::is_same_v<Sources, PixelView> && ...),
                  "give the images as PixelViews, or all as TypedPixelViews");
    return forEachPixel(window, std::forward<Op>(op), dst.as<PIX, N>(),
                        srcs.template as<const PIX, N>()...);
  }

  // The same for images of different types, each given as a TypedPixelView:
  //   forEachPixel(window, op, dst.as<float, 4>(), mask.as<const float, 1>())
  template <class Op, class Dst, class... Srcs>
  [[nodiscard]] bool forEachPixel(const OfxRectI& window, Op&& op, const Dst& dst,
                                  const Srcs&... srcs) const {
    static_assert(detail::IsTypedPixelView<Dst>::value &&
                      (detail::IsTypedPixelView<Srcs>::value && ...),
                  "give the pixel type and channel count, as forEachPixel<float, 4>, "
                  "or each image as a TypedPixelView");
    const auto run = [&op](int x, int y, int n, typename Dst::Channel* d,
                           typename Srcs::Channel*... s) {
      unsigned mask = 0;
      [[maybe_unused]] unsigned bit = 1;
      ((mask |= s ? bit : 0u, bit <<= 1u), ...);
      const auto loop = [&](auto present) {
        detail::pixelLoop<decltype(present)::value, Dst::kChannels, Srcs::kChannels...>(
            op, x, y, n, d, std::index_sequence_for<Srcs...>{}, s...);
      };
      detail::withMask(mask, loop,
                       std::make_integer_sequence<unsigned, (1u << sizeof...(Srcs))>{});
    };
    return forEachRun(window, run, dst, srcs...);
  }

  // Calls fn(x, y, n, dst, src...) for each run of n pixels of a row of the
  // window, starting at (x, y), for a kernel that runs its own loop over the
  // pixels. Each argument after n points to pixel (x, y) in its image, so
  // pixel x + i of a source of N channels is at src + i * N. A source pointer
  // is null for a run in which the source has no pixels. Returns false if the
  // host asked the effect to abort.
  template <class PIX, int N, class Fn, class... Sources>
  [[nodiscard]] bool forEachRow(const OfxRectI& window, Fn&& fn, const PixelView& dst,
                                const Sources&... srcs) const {
    static_assert((std::is_same_v<Sources, PixelView> && ...),
                  "give the images as PixelViews, or all as TypedPixelViews");
    return forEachRow(window, std::forward<Fn>(fn), dst.as<PIX, N>(),
                      srcs.template as<const PIX, N>()...);
  }

  // The same for images of different types, each given as a TypedPixelView.
  template <class Fn, class Dst, class... Srcs>
  [[nodiscard]] bool forEachRow(const OfxRectI& window, Fn&& fn, const Dst& dst,
                                const Srcs&... srcs) const {
    static_assert(detail::IsTypedPixelView<Dst>::value &&
                      (detail::IsTypedPixelView<Srcs>::value && ...),
                  "give the pixel type and channel count, as forEachRow<float, 4>, "
                  "or each image as a TypedPixelView");
    return forEachRun(window, fn, dst, srcs...);
  }

 private:
  template <class Run, class Dst, class... Srcs>
  bool forEachRun(const OfxRectI& window, const Run& run, const Dst& dst,
                  const Srcs&... srcs) const {
    const OfxRectI& b = dst.bounds();
    const OfxRectI w{std::max(window.x1, b.x1), std::max(window.y1, b.y1),
                     std::min(window.x2, b.x2), std::min(window.y2, b.y2)};
    if (dst.empty() || w.x1 >= w.x2 || w.y1 >= w.y2)
      return true;

    if (!dst.aligned() || !(srcs.aligned() && ...))
      return forEachRunOfCopies(w, run, std::index_sequence_for<Srcs...>{}, dst, srcs...);

    std::atomic<bool> stopped{false};
    const auto band = [&](const OfxRectI& rows) {
      const Run each = run;  // as pixelLoop() copies the kernel
      for (int y = rows.y1; y < rows.y2; ++y) {
        if (stopped.load(std::memory_order_relaxed))
          return;
        if (effect_ && effectSuite_->abort(effect_)) {
          stopped = true;
          return;
        }
        detail::forEachRunOfRow(y, rows.x1, rows.x2, each, dst, srcs...);
      }
    };
    if (!suites_)
      band(w);
    else if (executor_)
      multiThreadRows(executor_, *suites_, w, band, split_);
    else
      multiThreadRows(*suites_, w, band, split_);
    return !stopped;
  }

  // forEachRun() over aligned copies of the images, for rows that a host's
  // padding leaves misaligned.
  template <class Run, class Dst, class... Srcs, std::size_t... I>
  bool forEachRunOfCopies(const OfxRectI& window, const Run& run,
                          std::index_sequence<I...>, const Dst& dst,
                          const Srcs&... srcs) const {
    detail::AlignedCopy<Dst> d(dst, window);
    std::tuple<detail::AlignedCopy<Srcs>...> s{
        detail::AlignedCopy<Srcs>(srcs, window)...};
    const bool finished = forEachRun(window, run, d.view(), std::get<I>(s).view()...);
    d.putBack(dst);
    return finished;
  }

  const SuiteContainer* suites_ = nullptr;
  std::function<void(unsigned, detail::BandRef)> executor_;
  const OfxImageEffectSuiteV1* effectSuite_ = nullptr;
  OfxImageEffectHandle effect_ = nullptr;
  RowSplit split_;
};

}  // namespace openfx::plugin
