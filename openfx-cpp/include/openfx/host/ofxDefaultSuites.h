// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include <ofxCore.h>
#include <ofxMemory.h>
#include <ofxMessage.h>
#include <ofxMultiThread.h>
#include <ofxProgress.h>
#include <ofxTimeLine.h>

#include "openfx/host/ofxStringLifetime.h"
#include "openfx/ofxExceptions.h"
#include "openfx/ofxLog.h"
#include "openfx/ofxSuites.h"
#include "openfx/ofxVisibility.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// The generic suites every simple host provides: memory, multithreading,
// messages, progress and the timeline. A host that only needs the standard
// behaviour can register all of them with addDefaultSuites(). A host that
// wants different behaviour for one of these suites can register the others
// and add its own suite under the same name and version.

OPENFX_HIDDEN_BEGIN

namespace openfx::host {

// The frame range that the timeline suite reports, and the current time that
// the suite holds. Render threads may read the current time while another
// thread changes it.
struct Timeline {
  double first = 0;
  double last = 0;
  std::atomic<double> current = 0;
};

// The single Timeline instance that the timeline suite below reads and writes.
inline Timeline& timeline() {
  static Timeline instance;
  return instance;
}

// How the default multithread suite runs the thread functions of a
// multiThread call.
enum class MultiThreadMode {
  // On a pool of threads that persist from one call to the next, and on the
  // calling thread, which runs thread 0. The default.
  Pool,
  // On new threads, started for each call and joined before it returns.
  Spawn,
};

namespace detail {
inline std::atomic<MultiThreadMode> gMultiThreadMode{MultiThreadMode::Pool};
}  // namespace detail

// Chooses how later multiThread calls run, for every thread of the host.
inline void setMultiThreadMode(MultiThreadMode mode) { detail::gMultiThreadMode = mode; }
inline MultiThreadMode multiThreadMode() { return detail::gMultiThreadMode; }

namespace detail {

// Every entry point is noexcept, and each entry point that does any work runs
// that work through callAtCBoundary. An exception, such as a failed allocation
// or a thread or mutex that the system refuses, then reaches the plugin as a
// status instead of unwinding into the plugin. A null handle, or a null pointer
// for a return value, gives kOfxStatErrBadHandle.

// ---------------------------------------------------------------------------
// Memory
// ---------------------------------------------------------------------------

inline OfxStatus memoryAlloc(void*, size_t nBytes, void** data) noexcept {
  if (!data)
    return kOfxStatErrBadHandle;
  return callAtCBoundary(
      [&] {
        *data = std::malloc(nBytes ? nBytes : 1);
        return *data ? kOfxStatOK : kOfxStatErrMemory;
      },
      kOfxStatErrMemory);
}

inline OfxStatus memoryFree(void* data) noexcept {
  return callAtCBoundary([&] {
    std::free(data);
    return kOfxStatOK;
  });
}

// ---------------------------------------------------------------------------
// Multithreading: real threads, one recursive mutex per OfxMutexHandle.
// ---------------------------------------------------------------------------

// The suite's view of the current thread: the index of the thread function
// that it is running, and whether it is running one.
inline thread_local unsigned int tThreadIndex = 0;
inline thread_local bool tSpawned = false;

inline unsigned int numCPUs() {
  static const unsigned int n = std::max(1u, std::thread::hardware_concurrency());
  return n;
}

// Runs thread function `index` of `n` as one of the suite's threads, as its
// own entry call for the string lifetimes, and returns whether it returned
// without throwing. A C++ plugin can throw through the C function pointer,
// and an exception that escaped a thread would terminate the host. The
// thread's own index and spawned flag are restored afterwards, since the
// calling thread runs one of a pooled call's thread functions.
inline bool runThreadFunction(OfxThreadFunctionV1* func, unsigned int index,
                              unsigned int n, void* arg) noexcept {
  const unsigned int outerIndex = tThreadIndex;
  const bool outerSpawned = tSpawned;
  tThreadIndex = index;
  tSpawned = true;
  bool ok = true;
  try {
    Strings::EntryCall entry;
    func(index, n, arg);
  } catch (...) {
    logCurrentException("multiThread: thread {} of {}", index, n);
    ok = false;
  }
  tThreadIndex = outerIndex;
  tSpawned = outerSpawned;
  return ok;
}

// MultiThreadMode::Spawn: a new thread for each thread function.
inline OfxStatus spawnThreads(OfxThreadFunctionV1* func, unsigned int n, void* arg) {
  std::vector<std::thread> threads;
  threads.reserve(n);
  // A thread that fails to start must not take down the threads already
  // running, because destroying a joinable std::thread terminates the
  // program. So the failure is held until those threads have been joined,
  // and then becomes the status.
  OfxStatus status = kOfxStatOK;
  std::atomic<bool> threw{false};
  try {
    for (unsigned int i = 0; i < n; ++i)
      threads.emplace_back([=, &threw] {
        if (!runThreadFunction(func, i, n, arg))
          threw = true;
      });
  } catch (...) {
    logCurrentException("multiThread: starting {} threads", n);
    status = statusFromCurrentException(kOfxStatFailed);
  }
  for (auto& t : threads) t.join();
  return status == kOfxStatOK && threw ? kOfxStatFailed : status;
}

// MultiThreadMode::Pool: workers that persist from one call to the next.
// - A call gives each of its thread functions 1 to n-1 to an idle worker of
//   its own, and the calling thread runs thread function 0. Every thread
//   function therefore has its own thread from the start, as with Spawn.
// - When too few workers are idle, the call starts more. The pool grows to
//   the most thread functions that have run at once, and keeps its workers
//   until stopThreadPool().
// - If a worker cannot be started, the call starts a thread of its own for
//   that thread function. If that fails too, the call fails without running
//   any thread function.
class ThreadPool {
 public:
  // The pool's destructor stops and joins the workers when the program exits.
  // On Windows the pool is never destroyed: these suites may be built into a
  // DLL, whose static destructors run under the loader lock, where joining a
  // thread deadlocks. Windows ends the idle workers when the process exits,
  // and a host that unloads a DLL holding these suites calls
  // stopThreadPool() first.
  static ThreadPool& instance() {
#ifdef _WIN32
    static ThreadPool& pool = *new ThreadPool;
#else
    static ThreadPool pool;
#endif
    return pool;
  }

  ThreadPool() = default;
  ThreadPool(const ThreadPool&) = delete;
  ThreadPool& operator=(const ThreadPool&) = delete;
  ~ThreadPool() { stop(); }

  // Runs func(i, n, arg) for each i in [0, n), n >= 1, each on its own thread,
  // and returns once they have all returned: kOfxStatFailed if any threw, else
  // kOfxStatOK. Throws without running any if it cannot get the threads.
  OfxStatus run(OfxThreadFunctionV1* func, unsigned int n, void* arg) {
    Call call{func, n, arg};
    std::vector<std::unique_ptr<Worker>> own;  // threads of this call alone
    if (n > 1)
      assign(call, own);
    const bool ok = runThreadFunction(func, 0, n, arg);
    {
      std::unique_lock<std::mutex> lock(mutex_);
      finish(call, ok);
      call.finished.wait(lock, [&] { return call.unfinished == 0; });
    }
    for (const auto& w : own) w->thread.join();
    return call.threw ? kOfxStatFailed : kOfxStatOK;
  }

  // Stops and joins the workers, once they have returned from the thread
  // functions they were given. A later call starts new ones.
  void stop() {
    std::vector<std::unique_ptr<Worker>> workers;
    {
      const std::lock_guard<std::mutex> lock(mutex_);
      workers.swap(workers_);
      idle_.clear();
      for (const auto& w : workers) {
        w->stopping = true;
        w->wake.notify_one();
      }
    }
    for (const auto& w : workers) w->thread.join();
  }

 private:
  // One multiThread call. All but the arguments are guarded by mutex_.
  struct Call {
    Call(OfxThreadFunctionV1* func, unsigned int n, void* arg)
        : func(func), n(n), arg(arg), unfinished(n) {}
    OfxThreadFunctionV1* func;
    unsigned int n;
    void* arg;
    unsigned int unfinished;
    bool threw = false;
    std::condition_variable finished;  // the last thread function returned
  };

  // A thread that runs the thread functions it is given, one at a time. All
  // but the thread are guarded by mutex_.
  struct Worker {
    std::thread thread;
    std::condition_variable wake;  // given a thread function, or stopping
    Call* call = nullptr;          // the call and index of the thread function to run
    unsigned int index = 0;
    bool stopping = false;  // exit instead of waiting for another
  };

  // Gives thread functions 1 to n-1 of `call` to a thread each. They start
  // only once all of them have a thread, since they may wait for each other.
  // If one cannot get a thread, none of them run, and the exception is thrown
  // once the threads in `own` have exited.
  void assign(Call& call, std::vector<std::unique_ptr<Worker>>& own) {
    std::vector<Worker*> assigned;
    assigned.reserve(call.n - 1);
    std::unique_lock<std::mutex> lock(mutex_);
    try {
      for (unsigned int i = 1; i < call.n; ++i) {
        Worker& w = takeWorker(own);
        w.call = &call;
        w.index = i;
        assigned.push_back(&w);
      }
    } catch (...) {
      for (Worker* w : assigned) {
        w->call = nullptr;
        if (!w->stopping)
          idle_.push_back(w);
      }
      for (const auto& w : own) w->wake.notify_one();
      lock.unlock();
      for (const auto& w : own) w->thread.join();
      throw;
    }
    lock.unlock();
    for (Worker* w : assigned) w->wake.notify_one();
  }

  // Under mutex_: an idle worker, else a new one, else a new thread in `own`
  // that exits after its one thread function.
  Worker& takeWorker(std::vector<std::unique_ptr<Worker>>& own) {
    if (!idle_.empty()) {
      Worker* w = idle_.back();
      idle_.pop_back();
      return *w;
    }
    try {
      idle_.reserve(workers_.size() + 1);  // so that a worker can always go idle
      return startWorker(workers_);
    } catch (...) {
      logCurrentException("multiThread: starting worker {}", workers_.size());
    }
    Worker& w = startWorker(own);
    w.stopping = true;
    return w;
  }

  // Under mutex_, which the new thread waits for.
  Worker& startWorker(std::vector<std::unique_ptr<Worker>>& list) {
    list.push_back(std::make_unique<Worker>());
    Worker& w = *list.back();
    try {
      w.thread = std::thread([this, &w] { work(w); });
    } catch (...) {
      list.pop_back();
      throw;
    }
    return w;
  }

  void work(Worker& w) {
    std::unique_lock<std::mutex> lock(mutex_);
    for (;;) {
      w.wake.wait(lock, [&] { return w.call || w.stopping; });
      if (!w.call)
        return;
      Call& call = *w.call;
      const unsigned int index = w.index;
      lock.unlock();
      const bool ok = runThreadFunction(call.func, index, call.n, call.arg);
      lock.lock();
      w.call = nullptr;
      if (!w.stopping)
        idle_.push_back(&w);
      finish(call, ok);
    }
  }

  // Under mutex_. The caller may return as soon as it next holds the mutex,
  // so `call` is not touched after this.
  static void finish(Call& call, bool ok) {
    call.threw = call.threw || !ok;
    if (--call.unfinished == 0)
      call.finished.notify_one();
  }

  std::mutex mutex_;
  std::vector<std::unique_ptr<Worker>> workers_;
  std::vector<Worker*> idle_;  // workers waiting for a thread function
};

inline OfxStatus multiThread(OfxThreadFunctionV1 func, unsigned int nThreads,
                             void* arg) noexcept {
  if (!func)
    return kOfxStatFailed;
  if (tSpawned)  // "This function cannot be called recursively."
    return kOfxStatErrExists;
  return callAtCBoundary([&] {
    const unsigned int n = std::clamp(nThreads, 1u, numCPUs());
    if (multiThreadMode() == MultiThreadMode::Spawn)
      return spawnThreads(func, n, arg);
    return ThreadPool::instance().run(func, n, arg);
  });
}

inline OfxStatus multiThreadNumCPUs(unsigned int* n) noexcept {
  if (!n)
    return kOfxStatErrBadHandle;
  *n = numCPUs();
  return kOfxStatOK;
}

inline OfxStatus multiThreadIndex(unsigned int* index) noexcept {
  if (!index)
    return kOfxStatErrBadHandle;
  *index = tThreadIndex;
  return kOfxStatOK;
}

inline int multiThreadIsSpawnedThread() noexcept { return tSpawned; }

inline std::recursive_mutex* asMutex(OfxMutexHandle m) {
  return reinterpret_cast<std::recursive_mutex*>(m);
}

inline OfxStatus mutexCreate(OfxMutexHandle* mutex, int lockCount) noexcept {
  if (!mutex)
    return kOfxStatErrBadHandle;
  return callAtCBoundary([&] {
    auto m = std::make_unique<std::recursive_mutex>();
    int locked = 0;
    try {
      for (; locked < lockCount; ++locked) m->lock();
    } catch (...) {
      while (locked-- > 0) m->unlock();  // a mutex must not be destroyed while locked
      throw;
    }
    *mutex = reinterpret_cast<OfxMutexHandle>(m.release());
    return kOfxStatOK;
  });
}

inline OfxStatus mutexDestroy(OfxMutexHandle mutex) noexcept {
  if (!mutex)
    return kOfxStatErrBadHandle;
  return callAtCBoundary([&] {
    delete asMutex(mutex);
    return kOfxStatOK;
  });
}

inline OfxStatus mutexLock(OfxMutexHandle mutex) noexcept {
  if (!mutex)
    return kOfxStatErrBadHandle;
  return callAtCBoundary([&] {
    asMutex(mutex)->lock();
    return kOfxStatOK;
  });
}

inline OfxStatus mutexUnLock(OfxMutexHandle mutex) noexcept {
  if (!mutex)
    return kOfxStatErrBadHandle;
  return callAtCBoundary([&] {
    asMutex(mutex)->unlock();
    return kOfxStatOK;
  });
}

inline OfxStatus mutexTryLock(OfxMutexHandle mutex) noexcept {
  if (!mutex)
    return kOfxStatErrBadHandle;
  return callAtCBoundary(
      [&] { return asMutex(mutex)->try_lock() ? kOfxStatOK : kOfxStatFailed; });
}

// ---------------------------------------------------------------------------
// Messages and progress: written to the log.
// ---------------------------------------------------------------------------

inline std::string vformat(const char* fmt, va_list args) {
  va_list copy;
  va_copy(copy, args);
  int n = std::vsnprintf(nullptr, 0, fmt, copy);
  va_end(copy);
  std::string s(n > 0 ? n : 0, '\0');
  std::vsnprintf(s.data(), s.size() + 1, fmt, args);
  return s;
}

// The variadic entry points start and end their argument lists outside the
// guarded body, so that the list is ended however the body exits.

inline OfxStatus message(void* handle, const char* type, const char* id, const char* fmt,
                         ...) noexcept {
  va_list args;
  va_start(args, fmt);
  const OfxStatus s = callAtCBoundary([&] {
    std::string text = vformat(fmt ? fmt : "", args);
    openfx::Logger::info("plugin message [{}{}{}]: {}", type ? type : "", id ? " " : "",
                         id ? id : "", text);
    return type && std::strcmp(type, kOfxMessageQuestion) == 0 ? kOfxStatReplyYes
                                                               : kOfxStatOK;
  });
  va_end(args);
  (void)handle;
  return s;
}

inline OfxStatus setPersistentMessage(void* handle, const char* type, const char* id,
                                      const char* fmt, ...) noexcept {
  va_list args;
  va_start(args, fmt);
  const OfxStatus s = callAtCBoundary([&] {
    std::string text = vformat(fmt ? fmt : "", args);
    openfx::Logger::info("plugin persistent message [{}{}{}]: {}", type ? type : "",
                         id ? " " : "", id ? id : "", text);
    return kOfxStatOK;
  });
  va_end(args);
  (void)handle;
  return s;
}

inline OfxStatus clearPersistentMessage(void*) noexcept { return kOfxStatOK; }

inline OfxStatus progressStartV1(void*, const char* label) noexcept {
  return callAtCBoundary([&] {
    openfx::Logger::debug("progress start: {}", label ? label : "");
    return kOfxStatOK;
  });
}

inline OfxStatus progressStartV2(void*, const char* label, const char*) noexcept {
  return callAtCBoundary([&] {
    openfx::Logger::debug("progress start: {}", label ? label : "");
    return kOfxStatOK;
  });
}

inline OfxStatus progressUpdate(void*, double) noexcept { return kOfxStatOK; }

inline OfxStatus progressEnd(void*) noexcept {
  return callAtCBoundary([] {
    openfx::Logger::debug("progress end");
    return kOfxStatOK;
  });
}

// ---------------------------------------------------------------------------
// Timeline
// ---------------------------------------------------------------------------

inline OfxStatus getTime(void*, double* time) noexcept {
  if (!time)
    return kOfxStatErrBadHandle;
  return callAtCBoundary([&] {
    *time = timeline().current;
    return kOfxStatOK;
  });
}

inline OfxStatus gotoTime(void*, double time) noexcept {
  return callAtCBoundary([&] {
    timeline().current = time;
    return kOfxStatOK;
  });
}

inline OfxStatus getTimeBounds(void*, double* first, double* last) noexcept {
  if (!first || !last)
    return kOfxStatErrBadHandle;
  return callAtCBoundary([&] {
    *first = timeline().first;
    *last = timeline().last;
    return kOfxStatOK;
  });
}

}  // namespace detail

inline const OfxMemorySuiteV1* memorySuite() {
  static const OfxMemorySuiteV1 suite = {detail::memoryAlloc, detail::memoryFree};
  return &suite;
}

// Stops and joins the threads that the default multithread suite keeps
// between calls, while no multiThread call is running. A host calls this
// before it unloads a Windows DLL that holds these suites. A later call
// starts the threads again.
inline void stopThreadPool() { detail::ThreadPool::instance().stop(); }

inline const OfxMultiThreadSuiteV1* multiThreadSuite() {
  static const OfxMultiThreadSuiteV1 suite = {
      detail::multiThread,      detail::multiThreadNumCPUs,
      detail::multiThreadIndex, detail::multiThreadIsSpawnedThread,
      detail::mutexCreate,      detail::mutexDestroy,
      detail::mutexLock,        detail::mutexUnLock,
      detail::mutexTryLock,
  };
  return &suite;
}

inline const OfxMessageSuiteV1* messageSuiteV1() {
  static const OfxMessageSuiteV1 suite = {detail::message};
  return &suite;
}

inline const OfxMessageSuiteV2* messageSuiteV2() {
  static const OfxMessageSuiteV2 suite = {detail::message, detail::setPersistentMessage,
                                          detail::clearPersistentMessage};
  return &suite;
}

inline const OfxProgressSuiteV1* progressSuiteV1() {
  static const OfxProgressSuiteV1 suite = {detail::progressStartV1,
                                           detail::progressUpdate, detail::progressEnd};
  return &suite;
}

inline const OfxProgressSuiteV2* progressSuiteV2() {
  static const OfxProgressSuiteV2 suite = {detail::progressStartV2,
                                           detail::progressUpdate, detail::progressEnd};
  return &suite;
}

inline const OfxTimeLineSuiteV1* timeLineSuite() {
  static const OfxTimeLineSuiteV1 suite = {detail::getTime, detail::gotoTime,
                                           detail::getTimeBounds};
  return &suite;
}

// Registers all seven default suites in `suites` under their kOfx*Suite
// names and versions (message v1 and v2, progress v1 and v2).
inline void addDefaultSuites(SuiteContainer& suites) {
  suites.add(kOfxMemorySuite, 1, memorySuite());
  suites.add(kOfxMultiThreadSuite, 1, multiThreadSuite());
  suites.add(kOfxMessageSuite, 1, messageSuiteV1());
  suites.add(kOfxMessageSuite, 2, messageSuiteV2());
  suites.add(kOfxProgressSuite, 1, progressSuiteV1());
  suites.add(kOfxProgressSuite, 2, progressSuiteV2());
  suites.add(kOfxTimeLineSuite, 1, timeLineSuite());
}

}  // namespace openfx::host

OPENFX_HIDDEN_END
