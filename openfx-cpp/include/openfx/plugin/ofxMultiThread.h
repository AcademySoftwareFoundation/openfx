// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

// Plugin-side wrappers over OfxMultiThreadSuiteV1: the CPU count, the SMP
// entry point as a callable, a split of a window into bands of rows, one per
// thread, the executors that run those bands, and an RAII mutex.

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
#include "openfx/ofxVisibility.h"

OPENFX_HIDDEN_BEGIN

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

// The number of threads multiThreadRows() uses for `window`: about one for
// each minPixelsPerThread pixels, where a row wider than that counts as that
// wide, at least one, and at most numCPUs() or maxThreads, whichever is
// smaller (maxThreads == 0 means no limit but the CPUs).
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

// An executor runs the bands of multiThreadRows() and PixelProcessor. It is
// any callable `exec(nBands, band)` that calls band(index, count) for each
// index in [0, count) and returns once they have all returned, where count is
// nBands, or fewer if the executor runs fewer bands. If a band throws, the
// executor rethrows the exception once no band is still running.
// HostExecutor, the default, runs the bands on the host's threads, and
// InlineExecutor runs them on the calling thread. A plugin's own thread pool
// needs only a few lines to become one.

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

// Split `window` into bands of whole rows and call fn(band) for each, with the
// band count rowBandCount() gives, running the bands with `exec`. This is the
// split that Support's ImageProcessor makes. The bands differ in height by at
// most a row. A single band runs on the calling thread, without the executor.
// An empty window calls nothing. An exception from any band is rethrown here
// once every band has finished.
template <class Executor, class Fn>
void multiThreadRows(Executor&& exec, const SuiteContainer& suites,
                     const OfxRectI& window, Fn&& fn, unsigned minPixelsPerThread = 4096,
                     unsigned maxThreads = 0) {
  if (window.x2 <= window.x1 || window.y2 <= window.y1)
    return;
  const unsigned bands = rowBandCount(suites, window, minPixelsPerThread, maxThreads);
  if (bands == 1) {
    fn(window);
    return;
  }
  const auto height = static_cast<std::int64_t>(window.y2 - window.y1);
  exec(bands, [&](unsigned index, unsigned count) {
    OfxRectI band = window;
    band.y1 = window.y1 + static_cast<int>(height * index / count);
    band.y2 = window.y1 + static_cast<int>(height * (index + 1) / count);
    if (band.y1 < band.y2)
      fn(band);
  });
}

// The same, with one band per thread of the host's multithread suite.
template <class Fn>
void multiThreadRows(const SuiteContainer& suites, const OfxRectI& window, Fn&& fn,
                     unsigned minPixelsPerThread = 4096, unsigned maxThreads = 0) {
  multiThreadRows(HostExecutor(suites), suites, window, std::forward<Fn>(fn),
                  minPixelsPerThread, maxThreads);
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

OPENFX_HIDDEN_END
