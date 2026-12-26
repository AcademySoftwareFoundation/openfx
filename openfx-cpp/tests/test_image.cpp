// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

// The plugin-side Image and its pixels: the image's properties, including
// those that a GPU render may leave out, the pixel views that address an
// image's pixels, the split of a window's rows among threads, in a band per
// thread or in chunks that the threads take in turn, the pixel processor that
// runs a kernel over them, and the executors that run the threads.

#include <ofxCore.h>
#include <ofxGPURender.h>
#include <ofxImageEffect.h>
#include <openfx/host/ofxEffect.h>
#include <openfx/host/ofxPropertySet.h>
#include <openfx/plugin/ofxClip.h>
#include <openfx/plugin/ofxImage.h>
#include <openfx/plugin/ofxMultiThread.h>
#include <openfx/plugin/ofxProcessing.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstring>
#include <exception>
#include <functional>
#include <future>
#include <mutex>
#include <queue>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "fixture.h"
#include "harness.h"

namespace plugin = openfx::plugin;
namespace host = openfx::host;

namespace {

const openfx::SuiteContainer kNoSuites;

// A host image that no clip gave out, seen through a plugin::Image. The Image
// hands the handle back before it is destroyed, since there is no clip to
// release the image to.
struct LooseImage {
  LooseImage()
      : props(image.handle(), host::PropertySet::hostSuite()),
        wrapped(image.handle(), host::effectSuite(), host::PropertySet::suite()) {
    props.setType(kOfxTypeImage)
        .setPixelDepth(kOfxBitDepthFloat)
        .setComponents(kOfxImageComponentRGBA)
        .setBounds({0, 0, 4, 2});
  }
  ~LooseImage() { (void)wrapped.release(); }
  LooseImage(const LooseImage&) = delete;
  LooseImage& operator=(const LooseImage&) = delete;

  host::Image image;
  host::propsets::Image props;
  plugin::Image wrapped;
};

}  // namespace

TEST_CASE(an_opencl_image_has_no_data_or_row_bytes) {
  LooseImage cl;
  int memory = 0;
  cl.props.setOpenCLImage(&memory);
  CHECK(cl.wrapped.openCLImage() == &memory);
  CHECK(cl.wrapped.data() == nullptr);
  CHECK(cl.wrapped.rowBytes() == 0);
}

TEST_CASE(a_cpu_image_has_data_and_no_opencl_image) {
  LooseImage cpu;
  float pixels[2][4][4] = {};
  cpu.props.setData(pixels).setRowBytes(static_cast<int>(sizeof pixels[0]));
  CHECK(cpu.wrapped.data() == pixels);
  CHECK(cpu.wrapped.rowBytes() == static_cast<int>(sizeof pixels[0]));
  CHECK(cpu.wrapped.openCLImage() == nullptr);
}

TEST_CASE(an_image_gives_its_field_as_an_enum) {
  LooseImage image;
  image.props.setField(kOfxImageFieldUpper);
  CHECK(image.wrapped.fieldEnum() == openfx::Field::Upper);
  image.props.setField("MyHostField");
  CHECK(!image.wrapped.fieldEnum().has_value());
}

TEST_CASE(an_effect_instance_gives_its_context_as_an_enum) {
  tests::Effect general(kOfxImageEffectContextGeneral);
  tests::Instance instance(*general.contextDescriptor);
  const plugin::ImageEffect effect(instance.handle(), general.suites);
  CHECK(effect.instance().contextEnum() == openfx::Context::General);
}

TEST_CASE(a_clip_gives_its_frame_range_field_order_and_images_when_const) {
  tests::Effect effect;
  plugin::ImageEffect descriptor(effect.handle(), effect.suites);
  descriptor.defineClip(kOfxImageEffectSimpleSourceClipName);
  descriptor.defineClip(kOfxImageEffectOutputClipName);
  tests::Instance instance(*effect.contextDescriptor);
  host::Clip* source = instance.clip(kOfxImageEffectSimpleSourceClipName);
  host::propsets::ClipInstance(source->props().handle(), host::PropertySet::hostSuite())
      .setFrameRange({3, 9})
      .setFieldOrder(kOfxImageFieldLower);
  const plugin::ImageEffect wrapped(instance.handle(), effect.suites);
  const plugin::Clip clip = wrapped.clip(kOfxImageEffectSimpleSourceClipName);
  const OfxRangeD range = clip.frameRange();
  CHECK(range.min == 3 && range.max == 9);
  CHECK(clip.fieldOrderEnum() == openfx::Field::Lower);
  const plugin::Image image = clip.getImage(0);
  CHECK(static_cast<bool>(image));
}

TEST_CASE(reading_an_empty_image_or_clip_throws) {
  const plugin::Image empty;
  CHECK(!empty);
  CHECK_THROWS_AS(empty.bounds(), openfx::ImageNotFoundException);
  CHECK_THROWS_AS(empty.data(), openfx::ImageNotFoundException);
  CHECK_THROWS_AS(empty.depthEnum(), openfx::ImageNotFoundException);
  CHECK_THROWS_AS(empty.props(), openfx::ImageNotFoundException);
  try {
    (void)empty.rowBytes();
  } catch (const openfx::OfxException& e) {
    CHECK(e.code() == kOfxStatErrBadHandle);
    CHECK(std::string(e.what()).find("empty Image") != std::string::npos);
  }

  const plugin::Clip clip;
  CHECK_THROWS_AS(clip.name(), openfx::ClipNotFoundException);
  CHECK_THROWS_AS(clip.props(), openfx::ClipNotFoundException);
}

// ---------------------------------------------------------------------------
// PixelView: pixel addresses, read once from the image's properties
// ---------------------------------------------------------------------------

namespace {

// An image in memory with N channels of PIX per pixel, rows padded by `pad`
// bytes, and stored top down (negative row bytes) if asked. view() addresses
// it as a host would pass it: data is row 0, the bottom row.
template <class PIX, int N>
struct Buffer {
  Buffer(const OfxRectI& bounds, int pad = 0, bool topDown = false)
      : bounds(bounds),
        stride(static_cast<int>(sizeof(PIX)) * N * (bounds.x2 - bounds.x1) + pad),
        bytes(static_cast<std::size_t>(stride) * (bounds.y2 - bounds.y1)),
        topDown(topDown) {}

  std::byte* rowZero() {
    return topDown ? bytes.data() +
                         static_cast<std::ptrdiff_t>(stride) * (bounds.y2 - bounds.y1 - 1)
                   : bytes.data();
  }
  int rowBytes() const { return topDown ? -stride : stride; }
  openfx::PixelView view() {
    return {rowZero(), bounds, rowBytes(), static_cast<int>(sizeof(PIX)) * N};
  }
  // Channel c of pixel (x, y), found without the view. With an odd padding,
  // a channel may be misaligned, so it is read and written with memcpy.
  void* address(int x, int y, int c = 0) {
    return rowZero() + static_cast<std::ptrdiff_t>(y - bounds.y1) * rowBytes() +
           (static_cast<std::ptrdiff_t>(x - bounds.x1) * N + c) *
               static_cast<std::ptrdiff_t>(sizeof(PIX));
  }
  PIX get(int x, int y, int c) {
    PIX value{};
    std::memcpy(&value, address(x, y, c), sizeof value);
    return value;
  }
  // Every channel of every pixel, from f(x, y, c).
  template <class F>
  void fill(F f) {
    for (int y = bounds.y1; y < bounds.y2; ++y)
      for (int x = bounds.x1; x < bounds.x2; ++x)
        for (int c = 0; c < N; ++c) {
          const auto value = static_cast<PIX>(f(x, y, c));
          std::memcpy(address(x, y, c), &value, sizeof value);
        }
  }

  OfxRectI bounds;
  int stride;
  std::vector<std::byte> bytes;
  bool topDown;
};

}  // namespace

TEST_CASE(a_pixel_view_addresses_pixels_inside_its_bounds_only) {
  for (bool topDown : {false, true}) {
    Buffer<float, 4> image({-2, 3, 5, 7}, 12, topDown);
    const openfx::PixelView view = image.view();
    CHECK(view && !view.empty());
    CHECK(view.at<float>(-2, 3) == image.address(-2, 3, 0));
    CHECK(view.at<float>(4, 6) == image.address(4, 6, 0));
    CHECK(view.at(1, 5) == image.address(1, 5, 0));
    CHECK(view.at<float>(-3, 3) == nullptr);
    CHECK(view.at<float>(5, 3) == nullptr);
    CHECK(view.at<float>(0, 2) == nullptr);
    CHECK(view.at<float>(0, 7) == nullptr);

    const auto typed = view.as<const float, 4>();
    CHECK(typed.at(4, 6) == image.address(4, 6, 0));
    CHECK(typed.at(5, 6) == nullptr);
    CHECK(typed.row(4) == image.address(-2, 4, 0));
  }
}

TEST_CASE(a_pixel_view_takes_odd_row_padding) {
  Buffer<unsigned char, 3> image({0, 0, 5, 3}, 1);  // 16 bytes a row
  CHECK(image.view().rowBytes() == 16);
  const auto typed = image.view().as<unsigned char, 3>();
  CHECK(typed.at(4, 2) == image.address(4, 2, 0));
}

TEST_CASE(a_pixel_view_refuses_a_type_that_does_not_fit_its_pixels) {
  Buffer<float, 4> rgba({0, 0, 4, 4});
  CHECK_THROWS_AS((rgba.view().as<float, 3>()), openfx::OfxException);
  CHECK_THROWS_AS((rgba.view().as<unsigned short, 4>()), openfx::OfxException);
  try {
    (void)rgba.view().as<float, 1>();
    CHECK(false);
  } catch (const openfx::OfxException& e) {
    CHECK(e.code() == kOfxStatErrImageFormat);
  }
  CHECK((rgba.view().as<float, 4>().aligned()));
  // Row bytes that misalign a float.
  Buffer<float, 4> padded({0, 0, 4, 4}, 2);
  CHECK(!(padded.view().as<float, 4>().aligned()));
  // An empty view is empty whatever the type.
  const openfx::PixelView none;
  CHECK(!none);
  CHECK(none.at(0, 0) == nullptr);
  CHECK((none.as<float, 4>().empty()));
}

TEST_CASE(an_image_gives_its_pixels_from_its_properties) {
  LooseImage cpu;
  float pixels[2][4][4] = {};
  cpu.props.setData(pixels).setRowBytes(static_cast<int>(sizeof pixels[0]));
  const openfx::PixelView view = cpu.wrapped.pixels();
  CHECK(view.data() == pixels);
  CHECK(view.rowBytes() == static_cast<int>(sizeof pixels[0]));
  CHECK(view.pixelBytes() == 16);
  CHECK(view.depth() == openfx::PixelDepth::Float);
  CHECK(view.components() == openfx::PixelComponents::RGBA);
  CHECK(view.at<float>(3, 1) == &pixels[1][3][0]);

  // A missing image has no pixels; nor does one in a layout the enums lack.
  CHECK(plugin::Image().pixels().empty());
  cpu.props.setComponents("com.example.MyComponents");
  CHECK(cpu.wrapped.pixels().empty());
}

// ---------------------------------------------------------------------------
// multiThreadRows: Support's split of a window into bands of rows
// ---------------------------------------------------------------------------

namespace {

// The rows each band covered, checked to cover the window exactly once.
struct Bands {
  void operator()(const OfxRectI& band) {
    const std::lock_guard<std::mutex> lock(mutex);
    bands.push_back(band);
  }
  bool coverExactly(const OfxRectI& window) {
    std::sort(bands.begin(), bands.end(),
              [](const OfxRectI& a, const OfxRectI& b) { return a.y1 < b.y1; });
    int y = window.y1;
    for (const OfxRectI& band : bands) {
      if (band.x1 != window.x1 || band.x2 != window.x2 || band.y1 != y || band.y2 <= y)
        return false;
      y = band.y2;
    }
    return y == window.y2;
  }
  std::mutex mutex;
  std::vector<OfxRectI> bands;
};

}  // namespace

TEST_CASE(row_bands_follow_supports_rule) {
  tests::Effect effect;
  const unsigned cpus = plugin::numCPUs(effect.suites);
  // About one thread per 4096 pixels, a row wider than that counting as 4096.
  CHECK(plugin::rowBandCount(effect.suites, {0, 0, 64, 64}) == 1u);
  CHECK(plugin::rowBandCount(effect.suites, {0, 0, 64, 128}) == std::min(2u, cpus));
  CHECK(plugin::rowBandCount(effect.suites, {0, 0, 8192, 3}) == std::min(3u, cpus));
  CHECK(plugin::rowBandCount(effect.suites, {0, 0, 4000, 4000}) == cpus);
  CHECK(plugin::rowBandCount(effect.suites, {0, 0, 4000, 4000}, 4096, 2) ==
        std::min(2u, cpus));
  CHECK(plugin::rowBandCount(effect.suites, {0, 0, 4000, 4000}, 4096, 1) == 1);
  CHECK(plugin::rowBandCount(effect.suites, {0, 0, 0, 10}) == 1);
  // A host with no multithread suite has one CPU.
  CHECK(plugin::rowBandCount(openfx::SuiteContainer(), {0, 0, 4000, 4000}) == 1);
}

TEST_CASE(row_bands_cover_the_window_once_threaded_or_inline) {
  tests::Effect effect;
  const OfxRectI window{-5, 10, 300, 400};
  Bands threaded;
  plugin::multiThreadRows(effect.suites, window, threaded, 1000);
  CHECK(threaded.bands.size() == plugin::rowBandCount(effect.suites, window, 1000));
  CHECK(threaded.coverExactly(window));

  // One band, or no multithread suite: the calling thread runs the window.
  const auto caller = std::this_thread::get_id();
  const openfx::SuiteContainer* const threadSuites = &effect.suites;
  for (const openfx::SuiteContainer* suites : {threadSuites, &kNoSuites}) {
    std::thread::id ran;
    Bands inline_;
    plugin::multiThreadRows(
        *suites, window,
        [&](const OfxRectI& band) {
          ran = std::this_thread::get_id();
          inline_(band);
        },
        4096, suites == &kNoSuites ? 0 : 1);
    CHECK(ran == caller);
    CHECK(inline_.bands.size() == 1 && inline_.coverExactly(window));
  }

  // An empty window runs nothing.
  bool called = false;
  plugin::multiThreadRows(effect.suites, {0, 0, 10, 0},
                          [&](const OfxRectI&) { called = true; });
  CHECK(!called);
}

// ---------------------------------------------------------------------------
// PixelProcessor: a kernel over every pixel of a window
// ---------------------------------------------------------------------------

namespace {

// A value for channel c of pixel (x, y) that differs from pixel to pixel.
float pattern(int x, int y, int c) { return static_cast<float>(x * 100 + y * 10 + c); }

}  // namespace

TEST_CASE(a_processor_runs_a_kernel_over_the_window_on_the_hosts_threads) {
  tests::Effect effect;
  for (bool topDown : {false, true}) {
    Buffer<float, 4> src({0, 0, 200, 120}, 0, topDown);
    Buffer<float, 4> dst({0, 0, 200, 120}, 16, !topDown);
    src.fill(pattern);
    const OfxRectI window{10, 5, 190, 115};
    const float gain = 2.0f;
    CHECK(plugin::PixelProcessor(effect.suites)
              .setMinPixelsPerThread(1000)
              .forEachPixel<float, 4>(
                  window,
                  [=](float* out, const float* in) {
                    for (int c = 0; c < 4; ++c) out[c] = in[c] * gain;
                  },
                  dst.view(), src.view()));
    bool right = true;
    for (int y = 0; y < 120; ++y)
      for (int x = 0; x < 200; ++x) {
        const bool inside =
            x >= window.x1 && x < window.x2 && y >= window.y1 && y < window.y2;
        for (int c = 0; c < 4; ++c)
          right = right && dst.get(x, y, c) == (inside ? pattern(x, y, c) * gain : 0.0f);
      }
    CHECK(right);
  }
}

TEST_CASE(a_processor_gives_null_for_a_source_with_no_pixel_there) {
  // a covers the left of the window and b the bottom; neither covers the top
  // right. The missing image covers nothing.
  Buffer<float, 1> dst({0, 0, 8, 6});
  Buffer<float, 1> a({-3, -2, 5, 6});
  Buffer<float, 1> b({2, 0, 11, 3});
  a.fill([](int, int, int) { return 1; });
  b.fill([](int, int, int) { return 2; });
  const openfx::PixelView missing;
  CHECK(plugin::PixelProcessor().forEachPixel<float, 1>(
      {0, 0, 8, 6},
      [](float* out, const float* p, const float* q, const float* none) {
        out[0] = (p ? p[0] : 0) + (q ? q[0] : 0) + (none ? 100 : 0);
      },
      dst.view(), a.view(), b.view(), missing));
  bool right = true;
  for (int y = 0; y < 6; ++y)
    for (int x = 0; x < 8; ++x)
      right = right &&
              dst.get(x, y, 0) == (x < 5 ? 1.0f : 0.0f) + (y < 3 && x >= 2 ? 2.0f : 0.0f);
  CHECK(right);
}

TEST_CASE(a_processor_gives_a_kernel_coordinates_if_it_takes_them) {
  Buffer<float, 2> dst({-4, -4, 4, 4});
  CHECK(plugin::PixelProcessor().forEachPixel<float, 2>(
      {-4, -4, 4, 4},
      [](int x, int y, float* out) {
        out[0] = static_cast<float>(x);
        out[1] = static_cast<float>(y);
      },
      dst.view()));
  CHECK(dst.get(-4, 3, 0) == -4 && dst.get(-4, 3, 1) == 3);
  CHECK(dst.get(2, -1, 0) == 2 && dst.get(2, -1, 1) == -1);
}

TEST_CASE(a_processor_writes_nothing_outside_the_destination) {
  Buffer<float, 1> dst({0, 0, 4, 4}, 8);  // padding after each row
  int calls = 0;
  const auto count = [&](float* out) {
    out[0] = 1;
    ++calls;
  };
  CHECK(plugin::PixelProcessor().forEachPixel<float, 1>({-10, 2, 10, 10}, count,
                                                        dst.view()));
  CHECK(calls == 8);  // rows 2 and 3, clipped to the destination
  for (std::size_t i = 0; i < 2 * static_cast<std::size_t>(dst.stride); ++i)
    CHECK(dst.bytes[i] == std::byte{0});
  // No destination, or no overlap with it: nothing to do.
  CHECK(plugin::PixelProcessor().forEachPixel<float, 1>({0, 0, 4, 4}, count,
                                                        openfx::PixelView()));
  CHECK(plugin::PixelProcessor().forEachPixel<float, 1>({5, 5, 9, 9}, count, dst.view()));
  CHECK(calls == 8);
}

TEST_CASE(a_processor_runs_a_row_kernel_over_runs_of_pixels) {
  Buffer<unsigned char, 4> src({2, 0, 6, 4}, 3);  // odd padding
  Buffer<unsigned char, 4> dst({0, 0, 8, 4});
  src.fill([](int x, int y, int c) { return x + y + c; });
  std::vector<int> runs;
  std::mutex mutex;
  CHECK(plugin::PixelProcessor().forEachRow<unsigned char, 4>(
      {0, 0, 8, 4},
      [&](int x, int y, int n, unsigned char* out, const unsigned char* in) {
        {
          const std::lock_guard<std::mutex> lock(mutex);
          runs.push_back(n);
        }
        for (int i = 0; i < n * 4; ++i)
          out[i] = in ? static_cast<unsigned char>(in[i] + 1) : 0;
        (void)x;
        (void)y;
      },
      dst.view(), src.view()));
  CHECK(runs.size() == 12);  // three runs a row: before, over and after the source
  CHECK(dst.get(1, 2, 0) == 0);
  CHECK(dst.get(3, 2, 1) == 3 + 2 + 1 + 1);
  CHECK(dst.get(6, 2, 3) == 0);
}

TEST_CASE(a_processor_takes_images_of_different_types) {
  Buffer<float, 4> dst({0, 0, 3, 2});
  Buffer<float, 4> src({0, 0, 3, 2});
  Buffer<unsigned char, 1> mask({0, 0, 3, 2});
  src.fill([](int, int, int) { return 1; });
  mask.fill([](int x, int, int) { return x * 100; });
  CHECK(plugin::PixelProcessor().forEachPixel(
      {0, 0, 3, 2},
      [](float* out, const float* in, const unsigned char* m) {
        for (int c = 0; c < 4; ++c) out[c] = in[c] * static_cast<float>(m[0]);
      },
      dst.view().as<float, 4>(), src.view().as<const float, 4>(),
      mask.view().as<const unsigned char, 1>()));
  CHECK(dst.get(2, 1, 3) == 200.0f);
  CHECK(dst.get(0, 0, 0) == 0.0f);
}

namespace {

// An instance whose host asks it to abort after a number of abort queries.
class Aborting : public tests::Instance {
 public:
  using tests::Instance::Instance;
  bool abort() override { return ++queries > allowed; }
  std::atomic<int> queries{0};
  int allowed = 3;
};

}  // namespace

TEST_CASE(a_processor_stops_when_the_host_aborts) {
  tests::Effect effect;
  Aborting instance(*effect.contextDescriptor);
  instance.create();
  const plugin::ImageEffect wrapped(instance.handle(), effect.suites);
  Buffer<float, 1> dst({0, 0, 4, 10});
  int rows = 0;
  const bool finished =
      plugin::PixelProcessor(effect.suites, wrapped)
          .setMaxThreads(1)
          .forEachRow<float, 1>(
              {0, 0, 4, 10}, [&](int, int, int, float*) { ++rows; }, dst.view());
  CHECK(!finished);
  CHECK(rows == 3);  // one abort query per row
}

TEST_CASE(a_processor_handles_rows_misaligned_by_odd_padding) {
  for (bool topDown : {false, true}) {
    Buffer<float, 3> src({0, 0, 7, 5}, 1, topDown);
    Buffer<float, 3> dst({0, 0, 7, 5}, 3, !topDown);
    Buffer<float, 3> aligned({0, 0, 7, 5}, 4);
    src.fill(pattern);
    CHECK(!(src.view().as<const float, 3>().aligned()));
    const auto kernel = [](float* out, const float* in, const float* same) {
      for (int c = 0; c < 3; ++c) out[c] = in[c] + same[c] + 1;
    };
    // Writes a misaligned destination from a misaligned source.
    CHECK(plugin::PixelProcessor().forEachPixel<float, 3>(
        {1, 0, 7, 5}, kernel, dst.view(), src.view(), src.view()));
    bool right = true;
    for (int y = 0; y < 5; ++y)
      for (int x = 1; x < 7; ++x)
        for (int c = 0; c < 3; ++c) {
          right = right && dst.get(x, y, c) == 2 * pattern(x, y, c) + 1;
        }
    CHECK(right);
  }
}

// ---------------------------------------------------------------------------
// Executors: what runs the bands
// ---------------------------------------------------------------------------

namespace {

// An executor that records each band count it gets and runs the bands in
// reverse on the calling thread.
struct RecordingExecutor {
  template <class Band>
  void operator()(unsigned nBands, Band&& band) {
    counts.push_back(nBands);
    for (unsigned i = nBands; i-- > 0;) band(i, nBands);
  }
  std::vector<unsigned> counts;
};

// A plugin's own thread pool, kept for the life of the process: persistent
// threads that run tasks from a queue.
class ThreadPool {
 public:
  explicit ThreadPool(unsigned nThreads) {
    for (unsigned i = 0; i < nThreads; ++i) threads_.emplace_back([this] { work(); });
  }
  ~ThreadPool() {
    {
      const std::lock_guard<std::mutex> lock(mutex_);
      done_ = true;
    }
    wake_.notify_all();
    for (std::thread& t : threads_) t.join();
  }
  ThreadPool(const ThreadPool&) = delete;
  ThreadPool& operator=(const ThreadPool&) = delete;

  std::future<void> submit(std::function<void()> task) {
    std::packaged_task<void()> job(std::move(task));
    std::future<void> done = job.get_future();
    {
      const std::lock_guard<std::mutex> lock(mutex_);
      tasks_.push(std::move(job));
    }
    wake_.notify_one();
    return done;
  }

  bool owns(std::thread::id id) const {
    return std::any_of(threads_.begin(), threads_.end(),
                       [id](const std::thread& t) { return t.get_id() == id; });
  }

 private:
  void work() {
    for (;;) {
      std::packaged_task<void()> job;
      {
        std::unique_lock<std::mutex> lock(mutex_);
        wake_.wait(lock, [this] { return done_ || !tasks_.empty(); });
        if (tasks_.empty())
          return;
        job = std::move(tasks_.front());
        tasks_.pop();
      }
      job();
    }
  }

  std::mutex mutex_;
  std::condition_variable wake_;
  std::queue<std::packaged_task<void()>> tasks_;
  bool done_ = false;
  std::vector<std::thread> threads_;
};

// The executor over a ThreadPool that the bindings documentation shows: band 0
// runs on the calling thread, and the rest on the pool.
struct PoolExecutor {
  template <class Band>
  void operator()(unsigned nBands, const Band& band) const {
    std::vector<std::future<void>> rest;
    for (unsigned i = 1; i < nBands; ++i)
      rest.push_back(pool->submit([&band, i, nBands] { band(i, nBands); }));
    std::exception_ptr error;
    try {
      band(0, nBands);
    } catch (...) {
      error = std::current_exception();
    }
    for (std::future<void>& done : rest) {
      try {
        done.get();
      } catch (...) {
        if (!error)
          error = std::current_exception();
      }
    }
    if (error)
      std::rethrow_exception(error);
  }
  ThreadPool* pool;
};

// Applies a gain of 2 to src's pattern within `window` and checks dst.
bool gainsThePattern(const plugin::PixelProcessor& processor) {
  Buffer<float, 4> src({0, 0, 200, 120});
  Buffer<float, 4> dst({0, 0, 200, 120});
  src.fill(pattern);
  const bool finished = processor.forEachPixel<float, 4>(
      {0, 0, 200, 120},
      [](float* out, const float* in) {
        for (int c = 0; c < 4; ++c) out[c] = in[c] * 2;
      },
      dst.view(), src.view());
  bool right = true;
  for (int y = 0; y < 120; ++y)
    for (int x = 0; x < 200; ++x)
      for (int c = 0; c < 4; ++c)
        right = right && dst.get(x, y, c) == pattern(x, y, c) * 2;
  return finished && right;
}

}  // namespace

TEST_CASE(row_bands_run_on_the_executor_given) {
  tests::Effect effect;
  const OfxRectI window{-5, 10, 300, 400};
  const unsigned expected = plugin::rowBandCount(effect.suites, window, 1000);
  RecordingExecutor exec;
  Bands bands;
  plugin::multiThreadRows(exec, effect.suites, window, bands, 1000);
  CHECK(bands.coverExactly(window));
  CHECK(exec.counts == (expected == 1 ? std::vector<unsigned>{} : std::vector{expected}));

  // A single band runs on the calling thread without the executor.
  plugin::multiThreadRows(exec, effect.suites, {0, 0, 10, 10}, [](const OfxRectI&) {});
  CHECK(exec.counts.size() <= 1);

  // A processor takes a copy of its executor; std::ref passes this one.
  exec.counts.clear();
  CHECK(gainsThePattern(plugin::PixelProcessor(effect.suites)
                            .setMinPixelsPerThread(1000)
                            .setExecutor(std::ref(exec))));
  const unsigned processorBands =
      plugin::rowBandCount(effect.suites, {0, 0, 200, 120}, 1000);
  CHECK(exec.counts ==
        (processorBands == 1 ? std::vector<unsigned>{} : std::vector{processorBands}));
}

TEST_CASE(an_inline_executor_runs_every_band_on_the_calling_thread) {
  tests::Effect effect;
  const OfxRectI window{0, 0, 200, 120};
  const auto caller = std::this_thread::get_id();
  bool elsewhere = false;
  Bands bands;
  plugin::multiThreadRows(
      plugin::InlineExecutor(), effect.suites, window,
      [&](const OfxRectI& band) {
        elsewhere = elsewhere || std::this_thread::get_id() != caller;
        bands(band);
      },
      1000);
  CHECK(!elsewhere);
  CHECK(bands.bands.size() == plugin::rowBandCount(effect.suites, window, 1000));
  CHECK(bands.coverExactly(window));

  Buffer<float, 1> dst(window);
  CHECK(plugin::PixelProcessor(effect.suites)
            .setMinPixelsPerThread(1000)
            .setExecutor(plugin::InlineExecutor())
            .forEachPixel<float, 1>(
                window,
                [caller](float* out) {
                  out[0] = std::this_thread::get_id() == caller ? 1.0f : 0.0f;
                },
                dst.view()));
  bool onCaller = true;
  for (int y = 0; y < 120; ++y)
    for (int x = 0; x < 200; ++x) onCaller = onCaller && dst.get(x, y, 0) == 1.0f;
  CHECK(onCaller);
  CHECK(gainsThePattern(
      plugin::PixelProcessor(effect.suites).setExecutor(plugin::InlineExecutor())));
}

TEST_CASE(a_processor_runs_bands_on_a_plugins_own_thread_pool) {
  tests::Effect effect;
  ThreadPool pool(3);
  CHECK(gainsThePattern(plugin::PixelProcessor(effect.suites)
                            .setMinPixelsPerThread(1000)
                            .setExecutor(PoolExecutor{&pool})));

  // Band 0 runs on the calling thread and the rest on the pool.
  const OfxRectI window{0, 0, 200, 120};
  const auto caller = std::this_thread::get_id();
  std::mutex mutex;
  std::set<std::thread::id> threads;
  Bands bands;
  plugin::multiThreadRows(
      PoolExecutor{&pool}, effect.suites, window,
      [&](const OfxRectI& band) {
        {
          const std::lock_guard<std::mutex> lock(mutex);
          threads.insert(std::this_thread::get_id());
        }
        bands(band);
      },
      1000);
  CHECK(bands.coverExactly(window));
  CHECK(threads.count(caller) == 1);
  CHECK(threads.size() >= std::min<std::size_t>(bands.bands.size(), 2));
  for (const std::thread::id id : threads) CHECK(id == caller || pool.owns(id));
}

TEST_CASE(an_executor_rethrows_an_exception_from_a_band) {
  tests::Effect effect;
  ThreadPool pool(3);
  // Rows 0 and 100 throw: the first band, on the calling thread, and a later
  // one.
  const auto throws = [](plugin::PixelProcessor processor) {
    Buffer<float, 1> dst({0, 0, 200, 120});
    try {
      (void)processor.setMinPixelsPerThread(1000).forEachPixel<float, 1>(
          {0, 0, 200, 120},
          [](int, int y, float* out) {
            if (y == 0 || y == 100)
              throw std::runtime_error("row " + std::to_string(y));
            out[0] = 1;
          },
          dst.view());
    } catch (const std::runtime_error&) {
      return true;
    }
    return false;
  };
  // In bands, and in chunks of 7 rows.
  for (const unsigned k : {0u, 7u}) {
    CHECK(throws(plugin::PixelProcessor(effect.suites).setRowsPerChunk(k)));
    CHECK(throws(plugin::PixelProcessor(effect.suites)
                     .setRowsPerChunk(k)
                     .setExecutor(plugin::HostExecutor(effect.suites))));
    CHECK(throws(plugin::PixelProcessor(effect.suites)
                     .setRowsPerChunk(k)
                     .setExecutor(plugin::InlineExecutor())));
    CHECK(throws(plugin::PixelProcessor(effect.suites)
                     .setRowsPerChunk(k)
                     .setExecutor(PoolExecutor{&pool})));
  }

  // A band or chunk on the pool that throws, while the calling thread's first
  // one does not.
  if (plugin::rowBandCount(effect.suites, {0, 0, 200, 120}, 1000) > 1)
    for (const unsigned k : {0u, 7u})
      CHECK_THROWS_AS(plugin::multiThreadRows(
                          PoolExecutor{&pool}, effect.suites, {0, 0, 200, 120},
                          [](const OfxRectI& rows) {
                            if (rows.y1 > 0)
                              throw std::runtime_error("a later band");
                          },
                          plugin::RowSplit{1000, 0, k}),
                      std::runtime_error);
}

// ---------------------------------------------------------------------------
// Chunks: rows that the threads take in turn
// ---------------------------------------------------------------------------

TEST_CASE(row_chunks_cover_the_window_once_on_any_executor) {
  tests::Effect effect;
  ThreadPool pool(3);
  const auto caller = std::this_thread::get_id();
  for (const int k : {1, 7, 64, 1000})
    for (const int height : {1, 5, 64, 391})
      for (const unsigned maxThreads : {0u, 2u, 3u}) {
        const OfxRectI window{-3, 7, 10, 7 + height};
        const plugin::RowSplit split{1, maxThreads, static_cast<unsigned>(k)};
        const unsigned threads =
            std::min(plugin::rowBandCount(effect.suites, window, 1, maxThreads),
                     static_cast<unsigned>((height + k - 1) / k));
        // Every row once, in chunks of k rows from the top of the window, or
        // the whole window on the calling thread if there is one thread.
        const auto chunksOnce = [&](auto&& exec) {
          Bands chunks;
          std::atomic<bool> elsewhere{false};
          plugin::multiThreadRows(
              exec, effect.suites, window,
              [&](const OfxRectI& rows) {
                if (std::this_thread::get_id() != caller)
                  elsewhere = true;
                chunks(rows);
              },
              split);
          bool right = chunks.coverExactly(window);
          if (threads == 1)
            return right && chunks.bands.size() == 1 && !elsewhere;
          for (const OfxRectI& rows : chunks.bands)
            right = right && (rows.y1 - window.y1) % k == 0 &&
                    rows.y2 - rows.y1 == std::min(k, window.y2 - rows.y1);
          return right;
        };
        CHECK(chunksOnce(plugin::HostExecutor(effect.suites)));
        CHECK(chunksOnce(plugin::InlineExecutor()));
        CHECK(chunksOnce(PoolExecutor{&pool}));
        // The executor runs one band per thread, and none for a single thread.
        RecordingExecutor recording;
        CHECK(chunksOnce(std::ref(recording)));
        CHECK(recording.counts ==
              (threads == 1 ? std::vector<unsigned>{} : std::vector{threads}));
      }
}

TEST_CASE(a_chunked_processor_writes_what_a_banded_one_writes) {
  tests::Effect effect;
  ThreadPool pool(3);
  const OfxRectI bounds{0, 0, 200, 120};
  const auto kernel = [](int x, int y, float* out, const float* in) {
    for (int c = 0; c < 4; ++c)
      out[c] = in[c] * static_cast<float>(y) + static_cast<float>(x);
  };
  // An odd padding misaligns the rows, which the processor then works on
  // through aligned copies.
  for (const int pad : {0, 1}) {
    Buffer<float, 4> src(bounds, pad);
    src.fill(pattern);
    const auto render = [&](plugin::PixelProcessor processor) {
      Buffer<float, 4> dst(bounds, pad);
      const bool finished = processor.setMinPixelsPerThread(1000).forEachPixel<float, 4>(
          {3, 2, 197, 118}, kernel, dst.view(), src.view());
      return finished ? dst.bytes : std::vector<std::byte>();
    };
    const std::vector<std::byte> banded = render(plugin::PixelProcessor(effect.suites));
    CHECK(!banded.empty());
    for (const unsigned k : {1u, 7u, 1000u}) {
      CHECK(render(plugin::PixelProcessor(effect.suites).setRowsPerChunk(k)) == banded);
      CHECK(render(plugin::PixelProcessor(effect.suites)
                       .setRowsPerChunk(k)
                       .setExecutor(plugin::InlineExecutor())) == banded);
      CHECK(render(plugin::PixelProcessor(effect.suites)
                       .setRowsPerChunk(k)
                       .setExecutor(PoolExecutor{&pool})) == banded);
    }
  }
}

TEST_CASE(a_chunked_processor_stops_every_thread_when_the_host_aborts) {
  tests::Effect effect;
  ThreadPool pool(3);
  const OfxRectI window{0, 0, 64, 400};
  const unsigned threads = plugin::rowBandCount(effect.suites, window, 1);
  // The host aborts after 20 queries, one per row.
  const auto stops = [&](auto setExecutor) {
    Aborting instance(*effect.contextDescriptor);
    instance.allowed = 20;
    instance.create();
    const plugin::ImageEffect wrapped(instance.handle(), effect.suites);
    plugin::PixelProcessor processor(effect.suites, wrapped);
    setExecutor(processor);
    processor.setMinPixelsPerThread(1).setRowsPerChunk(7);
    Buffer<float, 1> dst(window);
    std::atomic<int> rows{0};
    const bool finished = processor.forEachRow<float, 1>(
        window, [&](int, int, int, float*) { ++rows; }, dst.view());
    // No row runs after the abort, and each thread asks at most once more.
    return !finished && rows == instance.allowed &&
           instance.queries <= instance.allowed + static_cast<int>(threads);
  };
  CHECK(stops([](plugin::PixelProcessor&) {}));
  CHECK(
      stops([](plugin::PixelProcessor& p) { p.setExecutor(plugin::InlineExecutor()); }));
  CHECK(stops([&](plugin::PixelProcessor& p) { p.setExecutor(PoolExecutor{&pool}); }));
}
