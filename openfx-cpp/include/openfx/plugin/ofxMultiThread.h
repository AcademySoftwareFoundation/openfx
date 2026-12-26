// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

// Plugin-side wrappers over OfxMultiThreadSuiteV1: the CPU count, the SMP
// entry point as a callable, a split of a window's rows among threads, as one
// band per thread or as chunks that the threads take in turn, the executors
// that run the threads, and an RAII mutex.

#include <ofxCore.h>
#include <ofxMultiThread.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <exception>
#include <functional>
#include <utility>

#include "openfx/ofxExceptions.h"
#include "openfx/ofxSuites.h"

namespace openfx::plugin {

namespace detail {

inline const OfxMultiThreadSuiteV1* requireThreadSuite(const SuiteContainer& suites) {
  const auto* suite = suites.get<OfxMultiThreadSuiteV1>();
  if (!suite)
    throw SuiteNotFoundException(kOfxStatErrMissingHostFeature, kOfxMultiThreadSuite);
  return suite;
}

// The customArg that multiThread passes to the host. It holds the callable and
// the first exception that any worker threw, since an exception must not cross
// the C boundary. The first worker to fail claims the flag and is the only one
// to write the error. The error is read only after the host's multiThread has
// joined every worker.
struct ThreadTask {
  const std::function<void(unsigned, unsigned)>* func;
  std::atomic<bool> failed{false};
  std::exception_ptr error;
};

// The thread function that the host calls from C. Everything in the catch
// handler is noexcept, so the handler cannot throw past this function either.
inline void threadTrampoline(unsigned threadIndex, unsigned threadMax,
                             void* customArg) noexcept {
  auto* task = static_cast<ThreadTask*>(customArg);
  try {
    (*task->func)(threadIndex, threadMax);
  } catch (...) {
    if (!task->failed.exchange(true))
      task->error = std::current_exception();
  }
}

}  // namespace detail

// The number of CPUs the host will let this plugin use, or 1 if the host has
// no multithread suite.
inline unsigned numCPUs(const SuiteContainer& suites) {
  const auto* suite = suites.get<OfxMultiThreadSuiteV1>();
  if (!suite)
    return 1;
  unsigned n = 1;
  OfxStatus status = suite->multiThreadNumCPUs(&n);
  if (status != kOfxStatOK)
    throw OfxException(status, "multiThreadNumCPUs");
  return n;
}

// The index of the calling thread within a multiThread call, or 0 outside one
// or if the host has no multithread suite.
inline unsigned threadIndex(const SuiteContainer& suites) {
  const auto* suite = suites.get<OfxMultiThreadSuiteV1>();
  if (!suite)
    return 0;
  unsigned index = 0;
  OfxStatus status = suite->multiThreadIndex(&index);
  if (status != kOfxStatOK)
    throw OfxException(status, "multiThreadIndex");
  return index;
}

// True if the caller is one of the threads the host spawned for multiThread.
// False if the host has no multithread suite.
inline bool isSpawnedThread(const SuiteContainer& suites) {
  const auto* suite = suites.get<OfxMultiThreadSuiteV1>();
  return suite && suite->multiThreadIsSpawnedThread() != 0;
}

// Run `func(index, count)` on `nThreads` threads and wait for them all.
// nThreads == 0 means one thread per CPU. An exception from any thread is
// rethrown here once all the threads have finished. With one thread, or if
// the host has no multithread suite, this calls func(0, 1) on the calling
// thread.
inline void multiThread(const SuiteContainer& suites, unsigned nThreads,
                        const std::function<void(unsigned index, unsigned count)>& func) {
  const auto* suite = suites.get<OfxMultiThreadSuiteV1>();
  if (nThreads == 0)
    nThreads = numCPUs(suites);
  if (!suite || nThreads <= 1) {
    func(0, 1);
    return;
  }

  detail::ThreadTask task;
  task.func = &func;
  OfxStatus status = suite->multiThread(detail::threadTrampoline, nThreads, &task);
  if (task.error)
    std::rethrow_exception(task.error);
  if (status != kOfxStatOK)
    throw OfxException(status, "multiThread");
}

// The number of threads that multiThreadRows() uses for `window`: about one for each
// minPixelsPerThread pixels, but at least one, and at most numCPUs() or maxThreads,
// whichever is smaller. If maxThreads is 0, only numCPUs() applies. No thread gets less
// than a row, so a row wider than minPixelsPerThread counts as that many pixels. With
// chunks, there are never more threads than chunks.
inline unsigned rowBandCount(const SuiteContainer& suites, const OfxRectI& window,
                             unsigned minPixelsPerThread = 4096,
                             unsigned maxThreads = 0) {
  if (window.x2 <= window.x1 || window.y2 <= window.y1 || maxThreads == 1)
    return 1;
  const auto perThread = static_cast<std::uint64_t>(std::max(minPixelsPerThread, 1u));
  const auto width = static_cast<std::uint64_t>(window.x2 - window.x1);
  const auto height = static_cast<std::uint64_t>(window.y2 - window.y1);
  const std::uint64_t wanted = std::min(width, perThread) * height / perThread;
  if (wanted <= 1)
    return 1;
  std::uint64_t limit = numCPUs(suites);
  if (maxThreads != 0)
    limit = std::min<std::uint64_t>(limit, maxThreads);
  return static_cast<unsigned>(std::max<std::uint64_t>(1, std::min(wanted, limit)));
}

// An executor runs the bands of multiThreadRows() and PixelProcessor. It is any
// callable `exec(nBands, band)` that:
//
// - calls band(index, count) for each index in [0, count), where count is nBands or
//   fewer
// - returns after they have all returned
// - if a band throws, waits for the bands that are still running and then rethrows the
//   exception
//
// With chunks (see RowSplit), each band takes chunks until none are left, so the whole
// window is processed even if the executor runs fewer bands.
//
// HostExecutor, the default, runs the bands on the host's threads. InlineExecutor runs
// them on the calling thread. It takes only a few lines to use a plugin's own thread
// pool as an executor.

// Runs the bands on the host's threads, through multiThread(). The suites must
// outlive the executor.
class HostExecutor {
 public:
  explicit HostExecutor(const SuiteContainer& suites) : suites_(&suites) {}

  template <class Band>
  void operator()(unsigned nBands, Band&& band) const {
    multiThread(*suites_, nBands, std::forward<Band>(band));
  }

 private:
  const SuiteContainer* suites_;
};

// Runs the bands one after another on the calling thread.
struct InlineExecutor {
  template <class Band>
  void operator()(unsigned nBands, Band&& band) const {
    for (unsigned i = 0; i < nBands; ++i) band(i, nBands);
  }
};

// How multiThreadRows() and PixelProcessor split a window's rows among threads.
// rowBandCount() calculates the number of threads from minPixelsPerThread and
// maxThreads.
//
// - If rowsPerChunk is 0, each thread gets one contiguous band of rows. Use this for a
//   kernel that costs about the same on every row.
// - Otherwise, each thread takes rowsPerChunk rows at a time until none are left. Use
//   this if the cost varies from row to row, so that all the threads finish at about
//   the same time.
struct RowSplit {
  unsigned minPixelsPerThread = 4096;
  unsigned maxThreads = 0;
  unsigned rowsPerChunk = 0;
};

// Split the rows of `window` among threads according to `split`, and call fn(rows) for
// each band or chunk, using `exec` to run the threads.
//
// - Without chunks, there is one band per thread, and the heights of the bands differ
//   by at most one row, as in Support's ImageProcessor.
// - With chunks, each call gets rowsPerChunk rows, or fewer for the last one. There
//   are never more threads than chunks.
// - If there is only one thread, fn gets the whole window on the calling thread, and
//   the executor isn't used. If the window is empty, fn isn't called.
// - If fn throws on any thread, the exception is rethrown here after every thread has
//   finished.
template <class Executor, class Fn>
void multiThreadRows(Executor&& exec, const SuiteContainer& suites,
                     const OfxRectI& window, Fn&& fn, const RowSplit& split = {}) {
  if (window.x2 <= window.x1 || window.y2 <= window.y1)
    return;
  const auto height = static_cast<std::int64_t>(window.y2 - window.y1);
  const std::int64_t chunk = split.rowsPerChunk;
  unsigned threads =
      rowBandCount(suites, window, split.minPixelsPerThread, split.maxThreads);
  if (chunk > 0)
    threads = static_cast<unsigned>(
        std::min<std::int64_t>(threads, (height + chunk - 1) / chunk));
  if (threads == 1) {
    fn(window);
    return;
  }
  if (chunk == 0) {
    exec(threads, [&](unsigned index, unsigned count) {
      OfxRectI band = window;
      band.y1 = window.y1 + static_cast<int>(height * index / count);
      band.y2 = window.y1 + static_cast<int>(height * (index + 1) / count);
      if (band.y1 < band.y2)
        fn(band);
    });
    return;
  }
  std::atomic<std::int64_t> next{0};
  exec(threads, [&](unsigned, unsigned) {
    for (;;) {
      const std::int64_t y = next.fetch_add(chunk, std::memory_order_relaxed);
      if (y >= height)
        return;
      OfxRectI rows = window;
      rows.y1 = window.y1 + static_cast<int>(y);
      rows.y2 = window.y1 + static_cast<int>(std::min(y + chunk, height));
      fn(rows);
    }
  });
}

// The same, with minPixelsPerThread and maxThreads given as arguments.
template <class Executor, class Fn>
void multiThreadRows(Executor&& exec, const SuiteContainer& suites,
                     const OfxRectI& window, Fn&& fn, unsigned minPixelsPerThread,
                     unsigned maxThreads = 0) {
  multiThreadRows(std::forward<Executor>(exec), suites, window, std::forward<Fn>(fn),
                  RowSplit{minPixelsPerThread, maxThreads, 0});
}

// The same, on the threads of the host's multithread suite.
template <class Fn>
void multiThreadRows(const SuiteContainer& suites, const OfxRectI& window, Fn&& fn,
                     const RowSplit& split = {}) {
  multiThreadRows(HostExecutor(suites), suites, window, std::forward<Fn>(fn), split);
}

// And with minPixelsPerThread and maxThreads given as arguments.
template <class Fn>
void multiThreadRows(const SuiteContainer& suites, const OfxRectI& window, Fn&& fn,
                     unsigned minPixelsPerThread, unsigned maxThreads = 0) {
  multiThreadRows(HostExecutor(suites), suites, window, std::forward<Fn>(fn),
                  RowSplit{minPixelsPerThread, maxThreads, 0});
}

// A host mutex, which is destroyed with mutexDestroy along with the Mutex. A
// Mutex can be used with std::lock_guard, std::unique_lock and std::scoped_lock.
// It can adopt a mutex that C code created, and can give the handle back with
// release().
class Mutex {
 public:
  // Create a mutex with mutexCreate. `lockCount` is the number of times the
  // mutex starts out locked.
  explicit Mutex(const SuiteContainer& suites, int lockCount = 0)
      : threadSuite_(detail::requireThreadSuite(suites)) {
    OfxStatus status = threadSuite_->mutexCreate(&mutex_, lockCount);
    if (status != kOfxStatOK)
      throw OfxException(status, "mutexCreate");
  }

  // Adopt a mutex that C code created with mutexCreate. From then on the Mutex
  // destroys that mutex.
  Mutex(OfxMutexHandle mutex, const OfxMultiThreadSuiteV1* threadSuite) noexcept
      : threadSuite_(threadSuite), mutex_(mutex) {}

  ~Mutex() { reset(); }

  Mutex(const Mutex&) = delete;
  Mutex& operator=(const Mutex&) = delete;

  Mutex(Mutex&& other) noexcept
      : threadSuite_(other.threadSuite_), mutex_(std::exchange(other.mutex_, nullptr)) {}

  Mutex& operator=(Mutex&& other) noexcept {
    if (this != &other) {
      reset();
      threadSuite_ = other.threadSuite_;
      mutex_ = std::exchange(other.mutex_, nullptr);
    }
    return *this;
  }

  // Destroy the mutex now, leaving this Mutex empty.
  void reset() noexcept {
    if (mutex_)
      threadSuite_->mutexDestroy(std::exchange(mutex_, nullptr));
  }

  // Hand the mutex to C code, leaving this Mutex empty. The C code must then
  // destroy the mutex with mutexDestroy.
  [[nodiscard]] OfxMutexHandle release() noexcept {
    return std::exchange(mutex_, nullptr);
  }

  void lock() {
    OfxStatus status = threadSuite_->mutexLock(mutex_);
    if (status != kOfxStatOK)
      throw OfxException(status, "mutexLock");
  }

  // Never throws, because the destructors of std::lock_guard and similar classes
  // call unlock(). A failure to unlock is logged instead.
  void unlock() noexcept {
    try {
      OfxStatus status = threadSuite_->mutexUnLock(mutex_);
      if (status != kOfxStatOK)
        throw OfxException(status, "mutexUnLock");
    } catch (...) {
      logCurrentException("Mutex::unlock");
    }
  }

  // True if the mutex was free and is now held by this thread. try_lock is the
  // name that std::unique_lock and std::lock call, and tryLock matches the
  // naming of the rest of these wrappers.
  bool try_lock() { return threadSuite_->mutexTryLock(mutex_) == kOfxStatOK; }
  bool tryLock() { return try_lock(); }

  OfxMutexHandle handle() const { return mutex_; }

 private:
  const OfxMultiThreadSuiteV1* threadSuite_;
  OfxMutexHandle mutex_{};
};

}  // namespace openfx::plugin
