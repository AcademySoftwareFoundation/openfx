// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

// A plugin for test_symbol_isolation.cpp. In its Load action it takes over the
// log, as a plugin that logs to a file of its own does: it sets the level, the
// handler and the context. The build gives it default symbol visibility and
// links it with the list of OFX entry points to export, as a plugin's build
// should, so only that list keeps its Logger apart from the host's.

#include <ofxCore.h>
#include <ofxImageEffect.h>
#include <openfx/ofxLog.h>

#include <chrono>
#include <cstring>
#include <string>

namespace {

void setHost(OfxHost*) {}

OfxStatus mainEntry(const char* action, const void*, OfxPropertySetHandle,
                    OfxPropertySetHandle) {
  if (std::strcmp(action, kOfxActionLoad) != 0)
    return kOfxStatReplyDefault;
  using openfx::Logger;
  Logger::setLevel(Logger::Level::Off);
  Logger::setLogHandler(
      [](Logger::Level, std::chrono::system_clock::time_point, const std::string&) {});
  Logger::setContext("takes-over-log");
  return kOfxStatOK;
}

OfxPlugin plugin = {kOfxImageEffectPluginApi,
                    1,
                    "org.openeffects.cpp.test.takesOverLog",
                    1,
                    0,
                    setHost,
                    mainEntry};

}  // namespace

int OfxGetNumberOfPlugins(void) { return 1; }
OfxPlugin* OfxGetPlugin(int nth) { return nth == 0 ? &plugin : nullptr; }
