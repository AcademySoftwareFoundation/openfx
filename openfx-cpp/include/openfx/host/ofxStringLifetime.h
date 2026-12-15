// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "openfx/ofxExceptions.h"
#include "openfx/ofxGuardedText.h"
#include "openfx/ofxVisibility.h"

OPENFX_HIDDEN_BEGIN

namespace openfx::host {

// Spec-based rules for string lifetimes: how long does a string returned by
// the host to a plugin last? As noted in issue #273, lifetimes may be stricter
// or less strict. At the time of writing, that issue has not been settled, so
// this provides several options a host can choose for testing.
//
// Under the strict lifetimes, every string is a copy in its own memory pages
// (openfx::GuardedText), which expires as early as its rule allows. The host
// then makes those pages inaccessible, so a plugin that reads the string too
// late crashes at the read instead of reading stale data.
//
// Under every lifetime, a string read from an image's property set also
// expires when the plugin releases the image. A string read from the host's
// own property set never expires: the host keeps it from load to unload
// (PropertySet::keepStrings()).
//
// An entry call is any call from the host into the plugin: an action, setHost,
// an interact's action, or a multithread thread function. On a thread with no
// entry call in progress, such as a thread the plugin started itself, each
// strict lifetime ends at the next suite call on that thread that returns a
// string.
enum class StringLifetime {
  // A pointer into the host's own storage, valid until the value changes.
  // Parameter strings are per-thread copies that meet the SameValue rule.
  // Properties meet SameValue too, as long as the host itself doesn't change a
  // string property while the plugin, inside an entry call, may still hold the
  // string. A host could do that by changing the property from its UI thread
  // during a render.
  Storage,
  // Valid until the innermost entry call on that thread returns, or until the
  // plugin changes the value the string came from, on any of its threads.
  EntryCall,
  // Like EntryCall, but the string also expires when the plugin, on the same
  // thread, reads the same property at the same index again, or the same
  // parameter at any time.
  SameValue,
  // Valid until the next suite call on that thread that returns a string, or
  // until the entry call returns.
  NextCall,
};

inline const char* stringLifetimeName(StringLifetime lifetime) {
  switch (lifetime) {
    case StringLifetime::Storage:
      return "storage";
    case StringLifetime::EntryCall:
      return "entry-call";
    case StringLifetime::SameValue:
      return "same-value";
    case StringLifetime::NextCall:
      return "next-call";
  }
  return "?";
}

inline std::optional<StringLifetime> stringLifetimeFromName(std::string_view name) {
  for (auto lifetime : {StringLifetime::Storage, StringLifetime::EntryCall,
                        StringLifetime::SameValue, StringLifetime::NextCall})
    if (name == stringLifetimeName(lifetime))
      return lifetime;
  return std::nullopt;
}

// Tracks the strings the host has returned to the plugin, per thread and per
// entry call, under the chosen lifetime. The property and parameter suites hand
// out strings through this class. Under StringLifetime::Storage it holds
// nothing.
class Strings {
 public:
  // Where a string was read from: the property set or parameter, the property
  // name (empty for a parameter's value), and the index. A parameter's value
  // counts as the same source at every time.
  struct Source {
    const void* owner;
    std::string_view name;
    int index;
  };

  static void setLifetime(StringLifetime lifetime) { state().lifetime = lifetime; }
  static StringLifetime lifetime() { return state().lifetime; }
  static bool strict() { return lifetime() != StringLifetime::Storage; }

  // Wraps each entry call. When the entry call ends, the strings returned
  // during that call expire.
  class EntryCall {
   public:
    EntryCall() : active_(strict()) {
      if (active_) {
        auto& t = thread();
        std::lock_guard lock(state().mutex);
        t.frames.emplace_back();
      }
    }
    ~EntryCall() {
      if (!active_)
        return;
      try {
        auto& frames = thread().frames;
        std::lock_guard lock(state().mutex);
        expire(frames.back());
        frames.pop_back();
      } catch (...) {
        logCurrentException("string lifetime: ending an entry call");
      }
    }
    EntryCall(const EntryCall&) = delete;
    EntryCall& operator=(const EntryCall&) = delete;

   private:
    bool active_;
  };

  // Called at the start of a suite call that returns strings, before its first
  // handOut(). If the lifetime ends at the next such call, the strings expire
  // here.
  static void beginStringCall() {
    if (!strict())
      return;
    auto& frames = thread().frames;
    std::lock_guard lock(state().mutex);
    if (lifetime() == StringLifetime::NextCall)
      for (auto& frame : frames) expire(frame);
    else if (frames.size() == 1)
      expire(frames.front());
  }

  // Returns a copy of value for the plugin, which expires as the lifetime
  // requires. Call this only under a strict lifetime.
  static const char* handOut(std::string_view value, const Source& from) {
    auto& frames = thread().frames;
    std::lock_guard lock(state().mutex);
    if (lifetime() == StringLifetime::SameValue)
      for (auto& frame : frames)
        expireIf(frame, [&](const Held& h) {
          return h.owner == from.owner && h.name == from.name && h.index == from.index;
        });
    Held h{GuardedText(value), from.owner, std::string(from.name), from.index};
    const char* text = h.text.c_str();
    frames.back().push_back(std::move(h));
    return text;
  }

  // Called when the plugin changes a value. The strings read from that value
  // expire on every thread. A change to a property covers every index, and a
  // change to a parameter covers every time. An empty name means every property.
  static void changed(const void* owner, std::string_view name = {}) {
    if (!strict())
      return;
    std::lock_guard lock(state().mutex);
    for (ThreadStrings* t : state().threads)
      for (auto& frame : t->frames)
        expireIf(frame, [&](const Held& h) {
          return h.owner == owner && (name.empty() || h.name == name);
        });
  }

  // Returns whether s is, or points into, one of the last kQuarantine strings
  // to expire. If the plugin passed such a string back, the host would fault
  // when reading it.
  static bool expired(const char* s) {
    if (!s || !strict())
      return false;
    std::lock_guard lock(state().mutex);
    const auto& q = state().quarantined;
    auto it = q.upper_bound(s);
    if (it == q.begin())
      return false;
    return std::prev(it)->second->contains(s);
  }

 private:
  struct Held {
    GuardedText text;
    const void* owner;
    std::string name;
    int index;
  };
  using Frame = std::vector<Held>;

  // The frames of one thread: the first frame is for when no entry call is in
  // progress, followed by one frame per entry call, innermost last.
  struct ThreadStrings {
    std::vector<Frame> frames = std::vector<Frame>(1);
    ThreadStrings() {
      std::lock_guard lock(state().mutex);
      state().threads.push_back(this);
    }
    ~ThreadStrings() {
      try {
        std::lock_guard lock(state().mutex);
        for (auto& frame : frames) expire(frame);
        auto& all = state().threads;
        all.erase(std::find(all.begin(), all.end(), this));
      } catch (...) {
        logCurrentException("string lifetime: ending a thread");
      }
    }
  };

  // The number of expired strings whose addresses stay reserved and
  // inaccessible before the addresses are given back for reuse.
  static constexpr std::size_t kQuarantine = 16384;

  struct State {
    std::mutex mutex;
    std::atomic<StringLifetime> lifetime{StringLifetime::Storage};
    std::vector<ThreadStrings*> threads;
    std::deque<GuardedText> quarantine;
    std::map<const char*, const GuardedText*> quarantined;
  };

  static State& state() {
    static State s;
    return s;
  }

  static ThreadStrings& thread() {
    thread_local ThreadStrings t;
    return t;
  }

  // Call these with the mutex held.
  template <class Pred>
  static void expireIf(Frame& frame, Pred pred) {
    auto keep = std::stable_partition(frame.begin(), frame.end(),
                                      [&](const Held& h) { return !pred(h); });
    for (auto it = keep; it != frame.end(); ++it) quarantine(std::move(*it));
    frame.erase(keep, frame.end());
  }
  static void expire(Frame& frame) noexcept {
    for (auto& h : frame) quarantine(std::move(h));
    frame.clear();
  }

  // If there is no room to keep the string, it is unmapped at once. It is still
  // inaccessible, but its addresses may be reused sooner.
  static void quarantine(Held&& h) noexcept {
    State& s = state();
    h.text.revoke();
    try {
      s.quarantine.push_back(std::move(h.text));
      s.quarantined.emplace(s.quarantine.back().c_str(), &s.quarantine.back());
    } catch (...) {
      return;
    }
    if (s.quarantine.size() > kQuarantine) {
      s.quarantined.erase(s.quarantine.front().c_str());
      s.quarantine.pop_front();
    }
  }
};

}  // namespace openfx::host

OPENFX_HIDDEN_END
