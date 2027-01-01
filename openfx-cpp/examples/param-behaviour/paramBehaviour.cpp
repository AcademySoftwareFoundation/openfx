// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

// Param behaviour: a plugin to try in a host. It copies its source, and has parameters
// that show whether the host respects their properties: a hidden one, one that isn't
// saved, one that can't be animated, and so on. It also shows how to use push buttons,
// messages and a progress bar, and how to set keyframes.

#include <ofxImageEffect.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include "../shared/pixelMath.h"
#include "openfx/ofxEnums.h"
#include "openfx/ofxPixels.h"
#include "openfx/plugin/ofxEffect.h"
#include "openfx/plugin/ofxMessage.h"
#include "openfx/plugin/ofxPluginBase.h"
#include "openfx/plugin/ofxProcessing.h"
#include "openfx/plugin/ofxProgress.h"

namespace ofx = openfx::plugin;
using openfx::PixelDepth;

namespace {

constexpr const char* kSourceClip = kOfxImageEffectSimpleSourceClipName;

constexpr const char* kEnablerParam = "enabler";
constexpr const char* kEnabledParam = "enabled";
constexpr const char* kPushParam = "push";
constexpr const char* kAnalyseParam = "analyse";
constexpr const char* kBrightnessParam = "brightness";

// The average of an RGBA image's colours, where white is 1.
template <class PIX>
double averageColour(const openfx::PixelView& pixels) {
  const OfxRectI bounds = pixels.bounds();
  const int width = bounds.x2 - bounds.x1;
  const int height = bounds.y2 - bounds.y1;
  if (width <= 0 || height <= 0)
    return 0;
  // Copy each row, because a host's rows may not be aligned for a PIX.
  std::vector<PIX> row(static_cast<std::size_t>(width) * 4);
  double sum = 0;
  for (int y = bounds.y1; y < bounds.y2; ++y) {
    std::memcpy(row.data(), pixels.at(bounds.x1, y), row.size() * sizeof(PIX));
    for (std::size_t i = 0; i < row.size(); i += 4)
      sum += static_cast<double>(row[i]) + row[i + 1] + row[i + 2];
  }
  return sum / (3.0 * width * height * examples::kWhite<PIX>);
}

double averageColour(const ofx::Image& image) {
  const openfx::PixelView pixels = image.pixels();
  if (pixels.empty())
    return 0;
  switch (pixels.depth().value_or(PixelDepth::None)) {
    case PixelDepth::Byte:
      return averageColour<std::uint8_t>(pixels);
    case PixelDepth::Short:
      return averageColour<std::uint16_t>(pixels);
    case PixelDepth::Float:
      return averageColour<float>(pixels);
    default:
      return 0;
  }
}

class ParamBehaviourPlugin : public ofx::ImageEffectPlugin {
 public:
  static constexpr const char* kIdentifier = "org.openeffects.cpp.paramBehaviour";

 protected:
  OfxStatus describe(ofx::ImageEffect& effect) override {
    effect.descriptor()
        .setLabel("C++ Param Behaviour")
        .setGrouping("OFX Example (C++)")
        .setSupportedContexts({kOfxImageEffectContextFilter})
        .setSupportedPixelDepths({kOfxBitDepthByte, kOfxBitDepthShort, kOfxBitDepthFloat})
        .setRenderThreadSafety(kOfxImageEffectRenderFullySafe)
        .setHostFrameThreading(false)
        // Analyse reads frames at times other than the current one.
        .setTemporalClipAccess(true);
    return kOfxStatOK;
  }

  OfxStatus describeInContext(ofx::ImageEffect& effect, std::string_view) override {
    effect.defineClip(kSourceClip)
        .setSupportedComponents({kOfxImageComponentRGBA})
        .setTemporalClipAccess(true);
    effect.defineClip(kOfxImageEffectOutputClipName)
        .setSupportedComponents({kOfxImageComponentRGBA});

    ofx::ParamSet params = effect.params();
    params.defineDouble("range")
        .setLabel("Range")
        .setHint("Accepts -1000 to 1000, with a slider from -100 to 100")
        .setDefaultValue(50)
        .setRange(-1000, 1000)
        .setDisplayRange(-100, 100);
    params.defineDouble("angle")
        .setLabel("Angle")
        .setHint("An angle in degrees, which a host may show as a dial")
        .setRange(-180, 180)
        .setDisplayRange(-180, 180)
        .setDoubleType(kOfxParamDoubleTypeAngle);
    params.defineBoolean("noRender")
        .setLabel("No Render")
        .setHint("Shouldn't cause a render when it changes")
        .setEvaluateOnChange(false);
    params.defineBoolean("secret")
        .setLabel("Secret")
        .setHint("Shouldn't be visible")
        .setSecret(true);
    params.defineBoolean("notSaved")
        .setLabel("Not Saved")
        .setHint("Shouldn't be saved in the project")
        .setPersistant(false);
    params.defineDouble("notAnimated")
        .setLabel("Not Animated")
        .setHint("Shouldn't accept keyframes")
        .setAnimates(false);

    params.defineBoolean(kEnablerParam)
        .setLabel("Enabler")
        .setHint("Enables the next parameter")
        .setDefaultValue(true)
        .setAnimates(false);
    params.defineDouble(kEnabledParam).setLabel("Enabled by Enabler");

    params.definePushButton(kPushParam).setLabel("Push Me").setHint("Shows a message");
    params.definePushButton(kAnalyseParam)
        .setLabel("Analyse")
        .setHint("Sets a keyframe of Brightness for each frame of the source");
    params.defineDouble(kBrightnessParam)
        .setLabel("Brightness")
        .setHint("The average brightness of the source, after Analyse");
    return kOfxStatOK;
  }

  OfxStatus createInstance(ofx::ImageEffect& effect) override {
    updateEnabled(effect.params());
    // Analyse needs frames from other times, which not every host can give.
    effect.params()
        .get<ofx::PushButtonParam>(kAnalyseParam)
        .accessor()
        .setEnabled(hostProps().temporalClipAccess());
    return kOfxStatOK;
  }

  // The host calls this when the user changes a parameter or presses a button.
  OfxStatus changedParam(ofx::ImageEffect& effect, const std::string& name,
                         const ofx::propsets::ActionInstanceChanged_InArgs&) override {
    if (name == kEnablerParam)
      updateEnabled(effect.params());
    else if (name == kPushParam)
      ofx::message(suites(), effect.handle(), kOfxMessageMessage, "",
                   "You pushed the button.");
    else if (name == kAnalyseParam)
      analyse(effect);
    else
      return kOfxStatReplyDefault;
    return kOfxStatOK;
  }

  OfxStatus render(ofx::ImageEffect& effect, ofx::ActionArgs& args) override {
    const OfxTime time = args.as<ofx::propsets::ImageEffectActionRender_InArgs>().time();
    const ofx::Image dst = effect.clip(kOfxImageEffectOutputClipName).getImage(time);
    if (!dst)
      return kOfxStatFailed;
    switch (dst.depthEnum().value_or(PixelDepth::None)) {
      case PixelDepth::Byte:
        return copy<std::uint8_t>(effect, args, dst);
      case PixelDepth::Short:
        return copy<std::uint16_t>(effect, args, dst);
      case PixelDepth::Float:
        return copy<float>(effect, args, dst);
      default:
        return kOfxStatErrImageFormat;
    }
  }

 private:
  static void updateEnabled(const ofx::ParamSet& params) {
    const bool enabled = params.get<ofx::BooleanParam>(kEnablerParam).getValue();
    params.get<ofx::DoubleParam>(kEnabledParam).accessor().setEnabled(enabled);
  }

  // Sets a keyframe of the brightness for each frame of the source.
  void analyse(const ofx::ImageEffect& effect) {
    const ofx::Clip source = effect.clip(kSourceClip);
    const OfxRangeD range = source.frameRange();  // it includes the last frame
    const int frames = static_cast<int>(std::floor(range.max - range.min)) + 1;

    ofx::ParamSet params = effect.params();
    auto brightness = params.get<ofx::DoubleParam>(kBrightnessParam);
    // The user can undo all of the keyframes at once. The edit and the progress bar end
    // when these objects are destroyed.
    const ofx::ParamSet::EditScope edit(params, "Analyse");
    ofx::Progress progress(effect.handle(), "Analysing", suites());
    brightness.deleteAllKeys();
    for (int i = 0; i < frames; ++i) {
      const OfxTime time = range.min + i;
      brightness.setValueAtTime(time, averageColour(source.getImage(time)));
      if (!progress.update(static_cast<double>(i + 1) / frames))
        return;  // the user cancelled
    }
  }

  template <class PIX>
  OfxStatus copy(ofx::ImageEffect& effect, ofx::ActionArgs& args, const ofx::Image& dst) {
    const auto in = args.as<ofx::propsets::ImageEffectActionRender_InArgs>();
    const ofx::Image src = effect.clip(kSourceClip).getImage(in.time());
    if (!examples::matches(src, dst))
      return kOfxStatErrImageFormat;
    const bool finished = ofx::PixelProcessor(suites(), effect)
                              .forEachPixel<PIX, 4>(
                                  in.renderWindow(),
                                  [](PIX* out, const PIX* source) {
                                    for (int c = 0; c < 4; ++c)
                                      out[c] = source ? source[c] : PIX(0);
                                  },
                                  dst.pixels(), src.pixels());
    return finished ? kOfxStatOK : kOfxStatFailed;
  }
};

using Entry = ofx::PluginEntry<ParamBehaviourPlugin>;

}  // namespace

int OfxGetNumberOfPlugins(void) { return Entry::numberOfPlugins(); }
OfxPlugin* OfxGetPlugin(int nth) { return Entry::get(nth); }
