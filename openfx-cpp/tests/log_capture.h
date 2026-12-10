// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

// The log handler the test run uses, and a capture of the log for the tests
// that are about what gets logged.

#include <openfx/ofxLog.h>

#include <chrono>
#include <cstdlib>
#include <string>

namespace tests {

// Many of the tests are about what the bindings do with a bad property name,
// a wrong type or a missing suite, and in each of those cases the bindings log
// a message before returning the status code that the test checks. The
// messages would drown out the results, so they are discarded unless
// OPENFX_TEST_LOG is set, in which case the default handler prints them.
inline void useRunLogHandler() {
  openfx::Logger::setLogHandler(
      std::getenv("OPENFX_TEST_LOG")
          ? openfx::Logger::LogHandler()
          : openfx::Logger::LogHandler([](openfx::Logger::Level,
                                          std::chrono::system_clock::time_point,
                                          const std::string&) {}));
}

// Restores the run's log handler and level on destruction, for a test that
// installs a handler of its own.
class RestoreLogHandler {
 public:
  RestoreLogHandler() : runLevel_(openfx::Logger::getLevel()) {}
  ~RestoreLogHandler() {
    useRunLogHandler();
    openfx::Logger::setLevel(runLevel_);
  }
  RestoreLogHandler(const RestoreLogHandler&) = delete;
  RestoreLogHandler& operator=(const RestoreLogHandler&) = delete;

 private:
  openfx::Logger::Level runLevel_;
};

// While it exists, collects the messages logged at the given level and above,
// one message per line. On destruction, restores the run's handler and level.
class LogCapture : RestoreLogHandler {
 public:
  explicit LogCapture(openfx::Logger::Level level = openfx::Logger::getLevel()) {
    openfx::Logger::setLevel(level);
    openfx::Logger::setLogHandler(
        [this](openfx::Logger::Level, std::chrono::system_clock::time_point,
               const std::string& message) { messages += message + "\n"; });
  }

  std::string messages;
};

}  // namespace tests
