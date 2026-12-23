// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

// A plugin that exports only the OFX entry points keeps its own copy of the
// bindings' state, apart from its host's. The plugin in
// plugins/takes_over_log.cpp takes over its log in its Load action, and the
// host's log must not change. On macOS, the dynamic loader merges the weak
// symbols that two binaries both export, so the two Loggers would become one
// if the plugin exported its Logger's symbols. The test program and the plugin
// are built with default visibility, and the plugin is linked with the list of
// entry points to export, so only that list keeps the symbols apart.

#include <ofxCore.h>
#include <ofxImageEffect.h>
#include <openfx/host/ofxHost.h>
#include <openfx/host/ofxPluginBinary.h>
#include <openfx/ofxLog.h>

#include <string>

#include "harness.h"
#include "log_capture.h"

TEST_CASE(a_plugin_that_takes_over_its_log_leaves_the_hosts_log_alone) {
  const std::string context = openfx::Logger::getContext();
  const tests::LogCapture log(openfx::Logger::Level::Info);
  const openfx::host::Host host;
  const auto binaries =
      openfx::host::PluginBinary::load(OPENFX_TEST_TAKES_OVER_LOG, host.ofx());
  CHECK(binaries.size() == 1);
  CHECK(binaries.at(0)->plugins().size() == 1);
  const OfxPlugin* plugin = binaries.at(0)->plugins().at(0);
  CHECK(plugin->mainEntry(kOfxActionLoad, nullptr, nullptr, nullptr) == kOfxStatOK);

  openfx::Logger::info("the host's log still works");
  CHECK(openfx::Logger::getLevel() == openfx::Logger::Level::Info);
  CHECK(openfx::Logger::getContext() == context);
  CHECK(log.messages == "the host's log still works\n");
}
