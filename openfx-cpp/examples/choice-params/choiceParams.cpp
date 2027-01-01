// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

// Choice parameters: a filter that scales red, green and blue by amounts from three
// menus, each defined in a different way. The difference matters when a later version of
// a plugin adds, removes or reorders the options, because a project saved with the old
// version must still load with the same choice.
//
// - red is a plain Choice parameter. A project saves the option's index, so later
//   versions can only add options at the end.
// - green is a Choice parameter with an order (OFX 1.5). Later versions still add
//   options at the end, but can show them anywhere in the menu.
// - blue is the bindings' Menu. A project saves the option's id, so later versions can
//   change the list freely. Use this for new plugins. On a host without StrChoice
//   parameters (OFX 1.5), it falls back to a plain Choice.

#include <ofxImageEffect.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <string_view>

#include "../shared/pixelMath.h"
#include "openfx/ofxEnums.h"
#include "openfx/plugin/ofxEffect.h"
#include "openfx/plugin/ofxParam.h"
#include "openfx/plugin/ofxPluginBase.h"
#include "openfx/plugin/ofxProcessing.h"

namespace ofx = openfx::plugin;
using openfx::PixelDepth;

namespace {

constexpr const char* kRedParam = "red_choice";
constexpr const char* kGreenParam = "green_choice";

// The scale for each option, by the option's index.
constexpr std::array<float, 3> kRedScales{0.0f, 0.5f, 1.0f};
constexpr std::array<float, 3> kGreenScales{0.0f, 1.0f, 0.5f};

const ofx::Menu& blueMenu() {
  static const ofx::Menu menu("blue_choice", {{"blue_0.0", "blue: none"},
                                              {"blue_0.5", "blue: some"},
                                              {"blue_1.0", "blue: lots"}});
  return menu;
}

// The scales of R, G and B at `time`.
std::array<float, 3> scalesAt(const ofx::ImageEffect& effect, OfxTime time) {
  const ofx::ParamSet params = effect.params();
  const auto scaleOf = [&](const char* name, const std::array<float, 3>& scales) {
    const int index = params.get<ofx::ChoiceParam>(name).getValueAtTime(time);
    return scales[static_cast<std::size_t>(std::clamp(index, 0, 2))];
  };
  const std::string blue = blueMenu().valueOf(params, time);
  return {scaleOf(kRedParam, kRedScales), scaleOf(kGreenParam, kGreenScales),
          blue == "blue_1.0"   ? 1.0f
          : blue == "blue_0.5" ? 0.5f
                               : 0.0f};
}

class ChoiceParamsPlugin : public ofx::ImageEffectPlugin {
 public:
  static constexpr const char* kIdentifier = "org.openeffects.cpp.choiceParams";

 protected:
  OfxStatus describe(ofx::ImageEffect& effect) override {
    effect.descriptor()
        .setLabel("C++ Choice Params")
        .setGrouping("OFX Example (C++)")
        .setSupportedContexts({kOfxImageEffectContextFilter})
        .setSupportedPixelDepths({kOfxBitDepthByte, kOfxBitDepthShort, kOfxBitDepthFloat})
        .setRenderThreadSafety(kOfxImageEffectRenderFullySafe)
        .setHostFrameThreading(false);
    return kOfxStatOK;
  }

  OfxStatus describeInContext(ofx::ImageEffect& effect, std::string_view) override {
    for (const char* clip :
         {kOfxImageEffectSimpleSourceClipName, kOfxImageEffectOutputClipName})
      effect.defineClip(clip).setSupportedComponents({kOfxImageComponentRGBA});

    ofx::ParamSet params = effect.params();
    params.defineChoice(kRedParam)
        .setLabel("Red")
        .setChoiceOption({"red: none", "red: some", "red: lots"})
        .setDefaultValue(2);

    // This plugin's first version had only "none" and "lots", so "some" has to be
    // option 2. The order, one number for each option, puts it between them in the menu.
    params.defineChoice(kGreenParam)
        .setLabel("Green")
        .setChoiceOption({"green: none", "green: lots", "green: some"})
        .setDefaultValue(1)
        .soft()  // ignore the next property on a host that doesn't have it
        .setChoiceOrder({0, 2, 1});

    blueMenu().define(params, "blue_1.0").common().setLabel("Blue");
    return kOfxStatOK;
  }

  OfxStatus render(ofx::ImageEffect& effect, ofx::ActionArgs& args) override {
    const OfxTime time = args.as<ofx::propsets::ImageEffectActionRender_InArgs>().time();
    const ofx::Image dst = effect.clip(kOfxImageEffectOutputClipName).getImage(time);
    if (!dst)
      return kOfxStatFailed;
    switch (dst.depthEnum().value_or(PixelDepth::None)) {
      case PixelDepth::Byte:
        return scale<std::uint8_t>(effect, args, dst);
      case PixelDepth::Short:
        return scale<std::uint16_t>(effect, args, dst);
      case PixelDepth::Float:
        return scale<float>(effect, args, dst);
      default:
        return kOfxStatErrImageFormat;
    }
  }

 private:
  template <class PIX>
  OfxStatus scale(ofx::ImageEffect& effect, ofx::ActionArgs& args,
                  const ofx::Image& dst) {
    const auto in = args.as<ofx::propsets::ImageEffectActionRender_InArgs>();
    const ofx::Image src =
        effect.clip(kOfxImageEffectSimpleSourceClipName).getImage(in.time());
    if (!examples::matches(src, dst))
      return kOfxStatErrImageFormat;

    const bool finished =
        ofx::PixelProcessor(suites(), effect)
            .forEachPixel<PIX, 4>(
                in.renderWindow(),
                [scales = scalesAt(effect, in.time())](PIX* out, const PIX* source) {
                  for (int c = 0; c < 3; ++c)
                    out[c] = source ? examples::toComponent<PIX>(source[c] * scales[c])
                                    : PIX(0);
                  out[3] = source ? source[3] : PIX(0);
                },
                dst.pixels(), src.pixels());
    return finished ? kOfxStatOK : kOfxStatFailed;
  }
};

using Entry = ofx::PluginEntry<ChoiceParamsPlugin>;

}  // namespace

int OfxGetNumberOfPlugins(void) { return Entry::numberOfPlugins(); }
OfxPlugin* OfxGetPlugin(int nth) { return Entry::get(nth); }
