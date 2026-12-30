// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

// Retimer: changes the speed of a clip, by blending the two source frames on each side of
// the time it needs. It shows how to fetch images at other times, how to tell the host
// which frames a render needs, and how to change the length of a clip.

#include <ofxImageEffect.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <string_view>

#include "../shared/blendImages.h"
#include "openfx/ofxEnums.h"
#include "openfx/plugin/ofxEffect.h"
#include "openfx/plugin/ofxPluginBase.h"
#include "openfx/plugin/ofxProcessing.h"

namespace ofx = openfx::plugin;
using openfx::Context;
using openfx::Field;

namespace {

constexpr const char* kSourceClip = kOfxImageEffectSimpleSourceClipName;

// In the retimer context, the host sets this parameter to the source time that it wants.
constexpr const char* kSourceTimeParam = kOfxImageEffectRetimerParamName;
// In the other contexts, the user sets the speed.
constexpr const char* kSpeedParam = "speed";
// Only a general effect can change the length of its clip.
constexpr const char* kDurationParam = "duration";

// The two source times to blend, and how far to go from the first to the second.
struct SourceFrames {
  double from, to, blend;
};

class RetimerPlugin : public ofx::ImageEffectPlugin {
 public:
  static constexpr const char* kIdentifier = "org.openeffects.cpp.retimer";

 protected:
  // The plugin is no use on a host that gives images only at the time of the render. A
  // host doesn't use a plugin that fails to load.
  OfxStatus load() override {
    return hostProps().temporalClipAccess() ? kOfxStatOK : kOfxStatErrMissingHostFeature;
  }

  OfxStatus describe(ofx::ImageEffect& effect) override {
    effect.descriptor()
        .setLabel("C++ Retimer")
        .setGrouping("OFX Example (C++)")
        .setSupportedContexts({kOfxImageEffectContextRetimer,
                               kOfxImageEffectContextFilter,
                               kOfxImageEffectContextGeneral})
        .setSupportedPixelDepths({kOfxBitDepthByte, kOfxBitDepthShort, kOfxBitDepthFloat})
        .setRenderThreadSafety(kOfxImageEffectRenderFullySafe)
        .setHostFrameThreading(false)
        // This plugin fetches images at times other than the render's.
        .setTemporalClipAccess(true);
    return kOfxStatOK;
  }

  OfxStatus describeInContext(ofx::ImageEffect& effect,
                              std::string_view context) override {
    effect.defineClip(kSourceClip)
        .setSupportedComponents({kOfxImageComponentRGBA, kOfxImageComponentAlpha})
        .setTemporalClipAccess(true);
    effect.defineClip(kOfxImageEffectOutputClipName)
        .setSupportedComponents({kOfxImageComponentRGBA, kOfxImageComponentAlpha});

    ofx::ParamSet params = effect.params();
    if (context == kOfxImageEffectContextRetimer) {
      // The host controls this parameter, so the plugin defines it and nothing more.
      params.defineDouble(kSourceTimeParam);
      return kOfxStatOK;
    }
    params.defineDouble(kSpeedParam)
        .setLabel("Speed")
        .setHint("The speed of the clip: 2 is twice as fast, and 0 is a freeze frame")
        .setDefaultValue(1)
        .setMin(0)
        .setDisplayRange(0, 4)
        .setIncrement(0.05)
        .setDoubleType(kOfxParamDoubleTypeScale);
    if (context == kOfxImageEffectContextGeneral)
      // The user has to choose the length. It can't come from the speed, since an
      // animated speed has no one length that is right.
      params.defineDouble(kDurationParam)
          .setLabel("Duration")
          .setHint("The length of the output, as a proportion of the source's length")
          .setDefaultValue(1)
          .setRange(0, 10)
          .setDisplayRange(0, 10)
          .setIncrement(0.1)
          .setAnimates(false)
          .setDoubleType(kOfxParamDoubleTypeScale);
    return kOfxStatOK;
  }

  // Gives the length of the output. A host asks only general effects for this.
  OfxStatus getTimeDomain(ofx::ImageEffect& effect, ofx::ActionArgs& out) override {
    if (effect.instance().contextEnum() != Context::General)
      return kOfxStatReplyDefault;
    const double duration =
        effect.params().get<ofx::DoubleParam>(kDurationParam).getValue();
    // A frame range includes its last frame, so 0 to 9 is ten frames.
    const OfxRangeD source = effect.clip(kSourceClip).frameRange();
    const double frames = std::round((source.max - source.min + 1) * duration);
    out.as<ofx::propsets::ImageEffectActionGetTimeDomain_OutArgs>().setFrameRange(
        {source.min, source.min + std::max(frames, 1.0) - 1});
    return kOfxStatOK;
  }

  // Tells the host which source frames a render needs, so that it can have them ready. If
  // a plugin doesn't say, the host assumes the frame at the time of the render.
  OfxStatus getFramesNeeded(ofx::ImageEffect& effect, ofx::ActionArgs& in,
                            ofx::ActionArgs& out) override {
    const OfxTime time =
        in.as<ofx::propsets::ImageEffectActionGetFramesNeeded_InArgs>().time();
    // These are whole frames. A frame of interlaced video includes both its fields.
    const SourceFrames frames = sourceFrames(effect, time, Field::None);
    out.as<ofx::FramesNeededOutArgs>().setClipFrameRanges(kSourceClip,
                                                          {{frames.from, frames.to}});
    return kOfxStatOK;
  }

  // If the time falls on a source frame, the output is that frame.
  OfxStatus isIdentity(ofx::ImageEffect& effect, ofx::ActionArgs& args,
                       ofx::ActionArgs& out) override {
    const auto in = args.as<ofx::propsets::ImageEffectActionIsIdentity_InArgs>();
    const SourceFrames frames =
        sourceFrames(effect, in.time(), in.fieldToRenderEnum().value_or(Field::None));
    if (frames.blend != 0)
      return kOfxStatReplyDefault;
    out.as<ofx::propsets::ImageEffectActionIsIdentity_OutArgs>()
        .setName(kSourceClip)
        .setTime(frames.from);
    return kOfxStatOK;
  }

  OfxStatus render(ofx::ImageEffect& effect, ofx::ActionArgs& args) override {
    const auto in = args.as<ofx::propsets::ImageEffectActionRender_InArgs>();
    const ofx::Image dst = effect.clip(kOfxImageEffectOutputClipName).getImage(in.time());
    if (!dst)
      return kOfxStatFailed;
    const SourceFrames frames =
        sourceFrames(effect, in.time(), in.fieldToRenderEnum().value_or(Field::None));
    const ofx::Clip source = effect.clip(kSourceClip);
    return examples::blendImages(ofx::PixelProcessor(suites(), effect), in.renderWindow(),
                                 dst, source.getImage(frames.from),
                                 source.getImage(frames.to),
                                 static_cast<float>(frames.blend));
  }

 private:
  // The source frames for the output at `time`.
  static SourceFrames sourceFrames(const ofx::ImageEffect& effect, OfxTime time,
                                   Field field) {
    const OfxRangeD range = effect.clip(kSourceClip).frameRange();
    // Interlaced video has an image every half frame, one for each field.
    const bool interlaced = field != Field::None;
    const double step = interlaced ? 0.5 : 1.0;
    const double last = interlaced ? range.max + 0.5 : range.max;

    // Before the first image and after the last there is nothing to blend with, so hold
    // that image.
    const double source = sourceTime(effect, time, range.min);
    if (source <= range.min)
      return {range.min, range.min, 0};
    if (source >= last)
      return {last, last, 0};
    const double from = std::floor(source / step) * step;
    return {from, std::min(from + step, last), (source - from) / step};
  }

  // The time in the source that the output at `time` shows.
  static double sourceTime(const ofx::ImageEffect& effect, OfxTime time, OfxTime start) {
    const ofx::ParamSet params = effect.params();
    if (effect.instance().contextEnum() == Context::Retimer)
      return params.get<ofx::DoubleParam>(kSourceTimeParam).getValueAtTime(time);
    // The speed may be animated, so add it up from the start of the clip.
    return start + params.get<ofx::DoubleParam>(kSpeedParam).getIntegral(start, time);
  }
};

using Entry = ofx::PluginEntry<RetimerPlugin>;

}  // namespace

int OfxGetNumberOfPlugins(void) { return Entry::numberOfPlugins(); }
OfxPlugin* OfxGetPlugin(int nth) { return Entry::get(nth); }
