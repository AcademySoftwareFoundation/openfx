// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

// What test_plugin_binary.cpp and its plugin, set_host.cpp, tell each other. The
// plugin gets this struct from the test's host as a suite.

#include <ofxCore.h>

#define kSetHostTestSuite "SetHostTestSuite"

struct SetHostTest {
  OfxStatus reply;  // what OfxSetHost returns

  // When the host called each entry point, counting from 1, or 0 if it didn't.
  int calls;
  int setHostCall;
  int getNumberCall;
};
