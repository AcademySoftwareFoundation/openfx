// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

// Two plugins in one binary. Each has its own source file, and this one lists them, in
// the order that the host sees.

#include "dot.h"
#include "gamma.h"
#include "openfx/plugin/ofxPluginBase.h"

namespace {
using Entries = openfx::plugin::PluginEntries<DotPlugin, GammaPlugin>;
}

int OfxGetNumberOfPlugins(void) { return Entries::numberOfPlugins(); }
OfxPlugin* OfxGetPlugin(int nth) { return Entries::get(nth); }
