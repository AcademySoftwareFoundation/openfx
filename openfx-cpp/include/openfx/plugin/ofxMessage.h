// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

// Plugin-side wrappers over OfxMessageSuiteV1 and V2. The caller passes the text
// already formatted (use openfx::format), and these wrappers hand it to the suite
// through a plain "%s", so a percent sign in the text cannot be taken as a
// conversion.

#include <ofxCore.h>
#include <ofxImageEffect.h>
#include <ofxMessage.h>

#include <string>

#include "openfx/ofxSuites.h"
#include "openfx/ofxVisibility.h"

OPENFX_HIDDEN_BEGIN

namespace openfx::plugin {

// Post a message and return the suite's status. For a kOfxMessageQuestion, the
// status is the user's reply, kOfxStatReplyYes or kOfxStatReplyNo.
// kOfxStatErrMissingHostFeature means the host has no message suite.
inline OfxStatus message(const SuiteContainer& suites, OfxImageEffectHandle effect,
                         const char* type, const char* id, const std::string& text) {
  if (const auto* v2 = suites.get<OfxMessageSuiteV2>())
    return v2->message(effect, type, id, "%s", text.c_str());
  if (const auto* v1 = suites.get<OfxMessageSuiteV1>())
    return v1->message(effect, type, id, "%s", text.c_str());
  return kOfxStatErrMissingHostFeature;
}

// Post a message that stays on the effect until cleared. V2 only.
inline OfxStatus setPersistentMessage(const SuiteContainer& suites,
                                      OfxImageEffectHandle effect, const char* type,
                                      const char* id, const std::string& text) {
  if (const auto* v2 = suites.get<OfxMessageSuiteV2>())
    return v2->setPersistentMessage(effect, type, id, "%s", text.c_str());
  return kOfxStatErrMissingHostFeature;
}

// Clear the effect's persistent message and any error state with it. V2 only.
inline OfxStatus clearPersistentMessage(const SuiteContainer& suites,
                                        OfxImageEffectHandle effect) {
  if (const auto* v2 = suites.get<OfxMessageSuiteV2>())
    return v2->clearPersistentMessage(effect);
  return kOfxStatErrMissingHostFeature;
}

}  // namespace openfx::plugin

OPENFX_HIDDEN_END
