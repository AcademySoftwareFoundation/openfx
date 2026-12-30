// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

// A plugin for test_plugin_binary.cpp, with an OfxSetHost. It records in the
// host's SetHostTest the order in which the host calls its entry points.

#include "set_host.h"

#include <ofxCore.h>
#include <ofxImageEffect.h>

namespace {

SetHostTest* gTest = nullptr;

void setHost(OfxHost*) {}

OfxStatus mainEntry(const char*, const void*, OfxPropertySetHandle,
                    OfxPropertySetHandle) {
  return kOfxStatReplyDefault;
}

OfxPlugin plugin = {kOfxImageEffectPluginApi,
                    1,
                    "org.openeffects.cpp.test.setHost",
                    1,
                    0,
                    setHost,
                    mainEntry};

}  // namespace

OfxStatus OfxSetHost(const OfxHost* host) {
  gTest = static_cast<SetHostTest*>(
      const_cast<void*>(host->fetchSuite(host->host, kSetHostTestSuite, 1)));
  gTest->setHostCall = ++gTest->calls;
  return gTest->reply;
}

int OfxGetNumberOfPlugins(void) {
  if (gTest)
    gTest->getNumberCall = ++gTest->calls;
  return 1;
}

OfxPlugin* OfxGetPlugin(int nth) { return nth == 0 ? &plugin : nullptr; }
