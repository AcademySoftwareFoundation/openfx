// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

// The default host's multithread suite, in each of its modes: a pool of
// threads that persist between calls, and new threads for each call.

#include <ofxMultiThread.h>
#include <ofxProperty.h>
#include <openfx/host/ofxDefaultSuites.h>
#include <openfx/host/ofxPropertySet.h>
#include <openfx/host/ofxStringLifetime.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>

#include "fixture.h"
#include "harness.h"

namespace host = openfx::host;
using host::MultiThreadMode;

namespace {

constexpr MultiThreadMode kModes[] = {MultiThreadMode::Pool, MultiThreadMode::Spawn};

const OfxMultiThreadSuiteV1* suite() { return host::multiThreadSuite(); }

unsigned cpus() {
  unsigned n = 0;
  suite()->multiThreadNumCPUs(&n);
  return n;
}

// Sets the suite's mode for one test, and restores the default after it.
class Mode {
 public:
  explicit Mode(MultiThreadMode mode) { host::setMultiThreadMode(mode); }
  ~Mode() { host::setMultiThreadMode(MultiThreadMode::Pool); }
  Mode(const Mode&) = delete;
  Mode& operator=(const Mode&) = delete;
};

// What the thread functions of one call saw.
struct Record {
  explicit Record(unsigned n) : runs(n) {}
  std::vector<std::atomic<int>> runs;
  std::atomic<bool> indexRight{true};
  std::atomic<bool> spawned{true};
  std::atomic<bool> nestedRefused{true};
  std::atomic<bool> firstOnCaller{false};
  std::thread::id caller = std::this_thread::get_id();
};

void record(unsigned index, unsigned, void* arg) {
  auto* r = static_cast<Record*>(arg);
  ++r->runs[index];
  unsigned i = 99;
  suite()->multiThreadIndex(&i);
  if (i != index)
    r->indexRight = false;
  if (!suite()->multiThreadIsSpawnedThread())
    r->spawned = false;
  if (suite()->multiThread([](unsigned, unsigned, void*) {}, 2, nullptr) !=
      kOfxStatErrExists)
    r->nestedRefused = false;
  if (index == 0 && std::this_thread::get_id() == r->caller)
    r->firstOnCaller = true;
}

}  // namespace

TEST_CASE(multi_thread_runs_each_thread_function_once_in_either_mode) {
  for (const MultiThreadMode mode : kModes) {
    const Mode use(mode);
    for (unsigned n : {1u, 2u, 3u, cpus(), cpus() + 5}) {
      const unsigned ran = std::min(n, cpus());
      Record r(ran);
      CHECK(suite()->multiThread(record, n, &r) == kOfxStatOK);
      for (unsigned i = 0; i < ran; ++i) CHECK(r.runs[i] == 1);
      CHECK(r.indexRight);
      CHECK(r.spawned);
      CHECK(r.nestedRefused);
      // The pool runs thread function 0 on the calling thread.
      CHECK(r.firstOnCaller == (mode == MultiThreadMode::Pool));
    }
    // The calling thread's own index and flag are back as they were.
    unsigned i = 99;
    CHECK(suite()->multiThreadIndex(&i) == kOfxStatOK);
    CHECK(i == 0);
    CHECK(!suite()->multiThreadIsSpawnedThread());
  }
}

// A thread function that throws fails the call, but only once every other
// thread function has returned, since they may still be using the caller's
// data.
TEST_CASE(multi_thread_fails_once_every_thread_function_has_returned) {
  static std::atomic<unsigned> finished{0};
  for (const MultiThreadMode mode : kModes) {
    const Mode use(mode);
    for (unsigned thrower : {0u, 1u}) {
      finished = 0;
      const OfxStatus status = suite()->multiThread(
          [](unsigned index, unsigned, void* arg) {
            if (index == *static_cast<unsigned*>(arg))
              throw std::runtime_error("thread function");
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            ++finished;
          },
          4, &thrower);
      CHECK(status == kOfxStatFailed);
      CHECK(finished == std::min(4u, cpus()) - 1);
    }
  }
}

// Each thread function is an entry call, so the strings it was given expire
// when it returns, even the ones given to thread function 0 on the calling
// thread, which has no entry call of its own here.
TEST_CASE(each_thread_function_is_an_entry_call) {
  const tests::Lifetime lifetime(host::StringLifetime::EntryCall);
  host::PropertySet props;
  props.define(kOfxPropName, host::PropertySet::Type::String, 1);
  props.set(kOfxPropName, 0, "name");
  struct Read {
    OfxPropertySetHandle handle;
    std::vector<char*> values;
  } read{props.handle(), std::vector<char*>(cpus())};
  for (const MultiThreadMode mode : kModes) {
    const Mode use(mode);
    std::fill(read.values.begin(), read.values.end(), nullptr);
    CHECK(suite()->multiThread(
              [](unsigned index, unsigned, void* arg) {
                auto* r = static_cast<Read*>(arg);
                host::PropertySet::suite()->propGetString(r->handle, kOfxPropName, 0,
                                                          &r->values[index]);
              },
              cpus(), &read) == kOfxStatOK);
    for (char* value : read.values) CHECK(host::Strings::expired(value));
  }
}

// Host threads calling at once, as a host that renders several frames at once
// does. In the pool, each call has workers of its own.
TEST_CASE(host_threads_can_call_multi_thread_at_once) {
  for (const MultiThreadMode mode : kModes) {
    const Mode use(mode);
    constexpr int kThreads = 8;
    const int calls = mode == MultiThreadMode::Pool ? 2000 : 100;
    std::atomic<long> total{0};
    std::atomic<long> expected{0};
    std::atomic<bool> allOk{true};
    std::vector<std::thread> hosts;
    hosts.reserve(kThreads);
    for (int t = 0; t < kThreads; ++t)
      hosts.emplace_back([&, t] {
        for (int c = 0; c < calls; ++c) {
          const unsigned n = 1 + static_cast<unsigned>((c + t) % 12);
          expected += std::min(n, cpus());
          if (suite()->multiThread(
                  [](unsigned, unsigned, void* arg) {
                    ++*static_cast<std::atomic<long>*>(arg);
                  },
                  n, &total) != kOfxStatOK)
            allOk = false;
        }
      });
    for (std::thread& h : hosts) h.join();
    CHECK(allOk);
    CHECK(total == expected);
  }
}

namespace {

// A barrier for a fixed number of threads, used again for each round. A
// thread that waits longer than the timeout breaks the barrier, after which
// every wait returns at once, so that a suite that does not run all the
// thread functions at once fails the test instead of hanging it.
class Barrier {
 public:
  explicit Barrier(unsigned n) : n_(n) {}

  void arriveAndWait() {
    std::unique_lock<std::mutex> lock(mutex_);
    const unsigned round = round_;
    if (++arrived_ == n_) {
      arrived_ = 0;
      ++round_;
      changed_.notify_all();
    } else if (!changed_.wait_for(lock, std::chrono::seconds(10),
                                  [&] { return round_ != round || broken_; }) ||
               round_ == round) {
      broken_ = true;
      changed_.notify_all();
    }
  }

  bool broken() {
    const std::lock_guard<std::mutex> lock(mutex_);
    return broken_;
  }

 private:
  std::mutex mutex_;
  std::condition_variable changed_;
  const unsigned n_;
  unsigned arrived_ = 0;
  unsigned round_ = 0;
  bool broken_ = false;
};

}  // namespace

// The specification says that multiThread "will spawn nThreads separate
// threads of computation", so each thread function runs on its own thread from
// the start, whatever other host threads' calls are running, and thread
// functions may wait for each other. Here every thread function of four host
// threads' calls waits for all the others.
TEST_CASE(thread_functions_can_wait_for_each_other) {
  for (const MultiThreadMode mode : kModes) {
    const Mode use(mode);
    constexpr unsigned kHostThreads = 4;
    const int rounds = mode == MultiThreadMode::Pool ? 500 : 50;
    Barrier barrier(kHostThreads * cpus());
    std::atomic<bool> allOk{true};
    std::vector<std::thread> hosts;
    hosts.reserve(kHostThreads);
    for (unsigned t = 0; t < kHostThreads; ++t)
      hosts.emplace_back([&] {
        for (int r = 0; r < rounds && !barrier.broken(); ++r)
          if (suite()->multiThread(
                  [](unsigned, unsigned, void* arg) {
                    static_cast<Barrier*>(arg)->arriveAndWait();
                  },
                  cpus(), &barrier) != kOfxStatOK)
            allOk = false;
      });
    for (std::thread& h : hosts) h.join();
    CHECK(allOk);
    CHECK(!barrier.broken());
  }
}

// The pool's workers can be stopped between calls, and start again when a
// later call needs them.
TEST_CASE(the_thread_pool_starts_again_after_it_is_stopped) {
  host::stopThreadPool();
  Record r(cpus());
  CHECK(suite()->multiThread(record, cpus(), &r) == kOfxStatOK);
  host::stopThreadPool();
  host::stopThreadPool();
  Record again(cpus());
  CHECK(suite()->multiThread(record, cpus(), &again) == kOfxStatOK);
  for (unsigned i = 0; i < cpus(); ++i) CHECK(r.runs[i] == 1 && again.runs[i] == 1);
}
