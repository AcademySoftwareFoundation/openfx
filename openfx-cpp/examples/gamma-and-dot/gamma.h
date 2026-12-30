// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include <string_view>

#include "openfx/plugin/ofxPluginBase.h"

// Gamma: brightens or darkens the midtones of an image.
class GammaPlugin : public openfx::plugin::ImageEffectPlugin {
 public:
  static constexpr const char* kIdentifier = "org.openeffects.cpp.gamma";

 protected:
  using ImageEffect = openfx::plugin::ImageEffect;
  using ActionArgs = openfx::plugin::ActionArgs;

  OfxStatus describe(ImageEffect& effect) override;
  OfxStatus describeInContext(ImageEffect& effect, std::string_view context) override;
  OfxStatus isIdentity(ImageEffect& effect, ActionArgs& in, ActionArgs& out) override;
  OfxStatus render(ImageEffect& effect, ActionArgs& args) override;
};
