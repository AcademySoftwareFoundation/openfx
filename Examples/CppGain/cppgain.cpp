// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

/** @file cppgain.cpp A gain/offset filter written entirely on the openfx-cpp
    plugin bindings: no suite is called directly, only through the wrappers in
    openfx/plugin/.
*/

#include <ofxColour.h>
#include <ofxGPURender.h>
#include <ofxImageEffect.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

#include "openfx/ofxLog.h"
#include "openfx/ofxMisc.h"
#include "openfx/ofxPixels.h"
#include "openfx/plugin/ofxDraw.h"
#include "openfx/plugin/ofxEffect.h"
#include "openfx/plugin/ofxInteract.h"
#include "openfx/plugin/ofxMessage.h"
#include "openfx/plugin/ofxMultiThread.h"
#include "openfx/plugin/ofxPluginBase.h"
#include "openfx/plugin/ofxProgress.h"

#ifdef __APPLE__
#  include "metal.h"
#endif

using namespace openfx;
using namespace openfx::plugin;

namespace {

// The parameter the overlay below shows and drags.
constexpr const char* kCentreParam = "centre";

// Gain per channel, or one gain for the colour channels; only the control in
// use is visible.
constexpr const char* kPerChannelParam = "perChannel";
constexpr const char* kGainParam = "gain";
constexpr const char* kLevelParam = "level";

// Added to the colour channels.
constexpr const char* kOffsetParam = "offset";

// Gain and offset for one pixel, in the order the components are stored.
struct Adjustment {
  std::array<double, 4> gain{1, 1, 1, 1};
  double offset{0};
};

// Processes one band of rows. PIX is the component type, and `scale` is the
// PIX value that represents 1.0, so float images pass through unscaled and
// unclamped. The offset lifts the colour channels only; alpha just gets its
// gain. An empty src (when the source has no image at this time) reads as
// transparent black, as does everything outside the source bounds.
template <typename PIX>
void gainRows(const Image& src, const Image& dst, const OfxRectI& window, int nComps,
              const Adjustment& adj, double scale, int y0, int y1, int yStep) {
  const OfxRectI srcBounds = src ? src.bounds() : OfxRectI{0, 0, 0, 0};
  const OfxRectI dstBounds = dst.bounds();
  constexpr bool isFloat = std::is_floating_point_v<PIX>;

  for (int y = y0; y < y1; y += yStep) {
    auto* dstRow = reinterpret_cast<PIX*>(static_cast<std::byte*>(dst.data()) +
                                          static_cast<std::ptrdiff_t>(y - dstBounds.y1) *
                                              dst.rowBytes());
    const PIX* srcRow = nullptr;
    if (src && y >= srcBounds.y1 && y < srcBounds.y2)
      srcRow = reinterpret_cast<const PIX*>(
          static_cast<const std::byte*>(src.data()) +
          static_cast<std::ptrdiff_t>(y - srcBounds.y1) * src.rowBytes());

    for (int x = window.x1; x < window.x2; ++x) {
      const bool inSrc = srcRow && x >= srcBounds.x1 && x < srcBounds.x2;
      PIX* out = dstRow + static_cast<std::ptrdiff_t>(x - dstBounds.x1) * nComps;
      for (int c = 0; c < nComps; ++c) {
        const auto offs = static_cast<std::ptrdiff_t>(x - srcBounds.x1) * nComps + c;
        double v = inSrc ? srcRow[offs] / scale : 0.0;
        v = v * adj.gain[c] + (c < 3 ? adj.offset : 0.0);
        out[c] = isFloat ? static_cast<PIX>(v)
                         : static_cast<PIX>(std::lround(std::clamp(v, 0.0, 1.0) * scale));
      }
    }
  }
}

#ifdef __APPLE__
// On Metal, the images are id<MTLBuffer>s. The kernel takes float RGBA in rows
// of whole pixels. For any other format the render fails, and the host retries
// on the CPU, as it does for any failed GPU render.
OfxStatus gainOnMetal(void* queue, const Image& src, const Image& dst,
                      const OfxRectI& window, const Adjustment& adj) {
  const auto fits = [](const Image& image) {
    return image.depthEnum() == PixelDepth::Float &&
           image.componentsEnum() == PixelComponents::RGBA &&
           image.rowBytes() % static_cast<int>(4 * sizeof(float)) == 0;
  };
  if (!fits(dst) || (src && !fits(src)))
    return kOfxStatGPURenderFailed;
  const auto metal = [](const Image& image) {
    return image ? cppgain::MetalImage{image.data(), image.bounds(), image.rowBytes()}
                 : cppgain::MetalImage{nullptr, {0, 0, 0, 0}, 0};
  };
  const float gain[4] = {static_cast<float>(adj.gain[0]), static_cast<float>(adj.gain[1]),
                         static_cast<float>(adj.gain[2]),
                         static_cast<float>(adj.gain[3])};
  try {
    cppgain::renderOnMetal(queue, metal(src), metal(dst), window, gain,
                           static_cast<float>(adj.offset));
  } catch (const std::runtime_error& e) {
    Logger::error("Metal render failed: {}", e.what());
    return kOfxStatGPURenderFailed;
  }
  return kOfxStatOK;
}
#endif

// An overlay for the "centre" parameter: a crosshair in a box that the pen
// drags around, drawn through the OFX 1.5 Draw suite.
//
// The overlay uses all of openfx/plugin/ofxInteract.h: the actions as virtuals,
// the interact's own per-instance state, the slave-to-param link that makes the
// host redraw when the parameter changes, and the effect behind the interact.
class CentreOverlay : public InteractPlugin<CentreOverlay> {
 public:
  // The crosshair's arms and the box around it, in screen pixels, and how
  // close the pen must come to grab the crosshair.
  static constexpr double kArm = 12;
  static constexpr double kBox = 5;
  static constexpr double kGrab = 8;

 protected:
  // What the overlay remembers between actions: whether the pen has grabbed it.
  struct State {
    bool grabbed = false;
  };

  OfxStatus createInstance(Interact& interact) override {
    interact.setInstanceData(new State);
    interact.slaveToParam(kCentreParam);  // a change to the parameter means a redraw
    return kOfxStatOK;
  }

  OfxStatus destroyInstance(Interact& interact) override {
    delete state(interact);
    interact.setInstanceData(nullptr);
    return kOfxStatOK;
  }

  OfxStatus draw(Interact& interact, ActionArgs& in) override {
    const OfxPointD scale = in.as<propsets::InteractActionDraw_InArgs>()
                                .pixelScale();  // canonical per screen pixel
    const OfxPointD centre = centreOf(interact);
    Draw draw(in, suites());

    draw.setColour(draw.getColour(state(interact)->grabbed
                                      ? kOfxStandardColourOverlaySelected
                                      : kOfxStandardColourOverlayDeselected));
    const std::array<OfxPointD, 4> arms{{{centre.x - kArm * scale.x, centre.y},
                                         {centre.x + kArm * scale.x, centre.y},
                                         {centre.x, centre.y - kArm * scale.y},
                                         {centre.x, centre.y + kArm * scale.y}}};
    draw.drawLines(arms);
    draw.drawRectangle({centre.x - kBox * scale.x, centre.y - kBox * scale.y},
                       {centre.x + kBox * scale.x, centre.y + kBox * scale.y});
    return kOfxStatOK;
  }

  OfxStatus penDown(Interact& interact, ActionArgs& in) override {
    const auto args = in.as<propsets::InteractActionPenDown_InArgs>();
    const OfxPointD pen = args.penPosition();
    const OfxPointD scale = args.pixelScale();
    const OfxPointD centre = centreOf(interact);
    if (std::abs(pen.x - centre.x) > kGrab * scale.x ||
        std::abs(pen.y - centre.y) > kGrab * scale.y)
      return kOfxStatReplyDefault;  // the pen is elsewhere; the host may use the event
    state(interact)->grabbed = true;
    interact.redraw();
    return kOfxStatOK;
  }

  OfxStatus penMotion(Interact& interact, ActionArgs& in) override {
    if (!state(interact)->grabbed)
      return kOfxStatReplyDefault;
    centreParam(interact).setValue(
        in.as<propsets::InteractActionPenMotion_InArgs>().penPosition());
    return kOfxStatOK;
  }

  OfxStatus penUp(Interact& interact, ActionArgs&) override {
    if (!state(interact)->grabbed)
      return kOfxStatReplyDefault;
    state(interact)->grabbed = false;
    interact.redraw();
    return kOfxStatOK;
  }

 private:
  static State* state(Interact& interact) {
    return static_cast<State*>(interact.instanceData());
  }
  static Double2DParam centreParam(Interact& interact) {
    return interact.effect().params().get<Double2DParam>(kCentreParam);
  }
  static OfxPointD centreOf(Interact& interact) {
    return centreParam(interact).getValue();
  }
};

class GainPlugin : public ImageEffectPlugin {
 public:
  static constexpr const char* kIdentifier = "org.openeffects.example.cppgain";

 protected:
  OfxStatus describe(ImageEffect& effect) override {
    propsets::EffectDescriptor desc = effect.descriptor();
    desc.setLabel("C++ Gain")
        .setGrouping("OFX Examples")
        .setSupportedContexts(
            {kOfxImageEffectContextFilter, kOfxImageEffectContextGeneral})
        .setSupportedPixelDepths({kOfxBitDepthFloat, kOfxBitDepthShort, kOfxBitDepthByte})
        .setRenderThreadSafety(kOfxImageEffectRenderFullySafe)
        .setSupportsTiles(true)
        .setSupportsMultiResolution(true)
        // The overlay draws through the Draw suite, so it is a V2 interact.
        // entryPoint() also gives the overlay this plugin's suites.
        .setOverlayInteractV2(CentreOverlay::entryPoint(suites()));
    // Properties an older host may not have.
    desc.soft()
        .setPluginDescription(
            "Multiplies the source by a gain per channel, or one for the colour "
            "channels, and adds an offset.")
        .setColourManagementStyle(kOfxImageEffectColourManagementBasic);
#ifdef __APPLE__
    // Float RGBA renders on Metal, the rest on the CPU (see render()).
    desc.soft().setMetalRenderSupported("true");
#endif
    return kOfxStatOK;
  }

  OfxStatus describeInContext(ImageEffect& effect, std::string_view context) override {
    effect.defineClip(kOfxImageEffectOutputClipName)
        .setSupportedComponents({kOfxImageComponentRGBA, kOfxImageComponentRGB});
    // A general effect may have nothing connected; it renders the offset over
    // transparent black.
    effect.defineClip(kOfxImageEffectSimpleSourceClipName)
        .setSupportedComponents({kOfxImageComponentRGBA, kOfxImageComponentRGB})
        .setOptional(context == kOfxImageEffectContextGeneral);

    // Every context defines the same parameters.
    paramNames_.clear();
    ParamSet params = effect.params();
    params.rememberNames(paramNames_);
    params.defineBoolean(kPerChannelParam)
        .setLabel("Per Channel")
        .setHint("Give each channel a gain of its own, or the colour channels one")
        .setDefaultValue(true);
    params.defineRGBA(kGainParam)
        .setLabel("Gain")
        .setHint("Multiplies each channel of the source")
        .setDefaultValue({1.0, 1.0, 1.0, 1.0})
        .setMin({0.0, 0.0, 0.0, 0.0})
        .setMax({10.0, 10.0, 10.0, 10.0})
        .setDisplayMax({4.0, 4.0, 4.0, 4.0});
    params.defineDouble(kLevelParam)
        .setLabel("Gain")
        .setHint("Multiplies the colour channels of the source")
        .setDefaultValue(1.0)
        .setMin(0.0)
        .setMax(10.0)
        .setDisplayMax(4.0)
        .setSecret(true);
    params.defineDouble(kOffsetParam)
        .setLabel("Offset")
        .setHint("Added to the colour channels after the gain")
        .setDefaultValue(0.0)
        .setMin(-1.0)
        .setMax(1.0);
    // A spatial parameter that the overlay shows. Its default is in normalised
    // coordinates, so the host puts the default at the centre of whatever the
    // project turns out to be.
    params.defineDouble2D(kCentreParam)
        .setLabel("Centre")
        .setHint("Where the overlay's crosshair sits; drag it with the pen")
        .setDoubleType(kOfxParamDoubleTypeXYAbsolute)
        .setDefaultValue({0.5, 0.5})
        .setDefaultCoordinateSystem(kOfxParamCoordinatesNormalised);
    params.definePage("Main").setPageChild(
        {kPerChannelParam, kGainParam, kLevelParam, kOffsetParam, kCentreParam});
    return kOfxStatOK;
  }

  // An instance shows the gain control that its saved mode uses, and switches
  // controls when the mode changes.
  OfxStatus createInstance(ImageEffect& effect) override {
    showGain(effect.params());
    return kOfxStatOK;
  }

  OfxStatus instanceChanged(ImageEffect& effect, ActionArgs& args) override {
    if (args.as<propsets::ActionInstanceChanged_InArgs>().name() != kPerChannelParam)
      return kOfxStatReplyDefault;
    showGain(effect.params());
    return kOfxStatOK;
  }

  // With a source, the host chooses the output components. With no source, a
  // host may offer the output no components at all, as some hosts do, and then
  // give the output images with no pixels.
  OfxStatus getClipPreferences(ImageEffect& effect, ActionArgs& out) override {
    if (effect.clip(kOfxImageEffectSimpleSourceClipName).connected())
      return kOfxStatReplyDefault;
    out.as<ClipPreferencesOutArgs>().setClipComponents(kOfxImageEffectOutputClipName,
                                                       kOfxImageComponentRGBA);
    return kOfxStatOK;
  }

  // Gain is colourspace-agnostic, so the output uses whichever colourspace the
  // host would most like, or else the source clip's own colourspace.
  OfxStatus getOutputColourspace(ImageEffect&, ActionArgs& in, ActionArgs& out) override {
    const std::vector<CStringView> preferred =
        in.as<propsets::ImageEffectActionGetOutputColourspace_InArgs>()
            .soft()
            .preferredColourspacesAll();
    out.as<propsets::ImageEffectActionGetOutputColourspace_OutArgs>().setColourspace(
        !preferred.empty() && !preferred[0].empty()
            ? preferred[0].c_str()
            : clipColourspaceRef(kOfxImageEffectSimpleSourceClipName).c_str());
    return kOfxStatOK;
  }

  OfxStatus render(ImageEffect& effect, ActionArgs& args) override {
    auto in = args.as<propsets::ImageEffectActionRender_InArgs>();
    const OfxTime time = in.time();
    const OfxRectI window = in.renderWindow();

    ParamSet params = effect.params();
    // What a render was asked for, compactly, for a log that ends in a crash.
    if (Logger::getLevel() <= Logger::Level::Debug)
      Logger::debug("render at {}: {}", time, params.valuesChanged(paramNames_, time));
    Adjustment adj;
    if (params.get<BooleanParam>(kPerChannelParam).getValueAtTime(time)) {
      const OfxRGBAColourD gain = params.get<RGBAParam>(kGainParam).getValueAtTime(time);
      adj.gain = {gain.r, gain.g, gain.b, gain.a};
    } else {
      const double level = params.get<DoubleParam>(kLevelParam).getValueAtTime(time);
      adj.gain = {level, level, level, 1.0};
    }
    adj.offset = params.get<DoubleParam>(kOffsetParam).getValueAtTime(time);

    Clip srcClip = effect.clip(kOfxImageEffectSimpleSourceClipName);
    Clip dstClip = effect.clip(kOfxImageEffectOutputClipName);
    Image src = srcClip.getImage(time);
    Image dst = dstClip.getImage(time);
    if (!dst)
      return kOfxStatFailed;
#ifdef __APPLE__
    if (const RenderDevice device = renderDevice(args);
        device.api == RenderDevice::Api::Metal)
      return gainOnMetal(device.queue, src, dst, window, adj);
#endif

    const auto depth = dst.depthEnum();
    const auto components = dst.componentsEnum();
    const bool renderable =
        depth && components && *depth != PixelDepth::Half && *depth != PixelDepth::None &&
        (*components == PixelComponents::RGBA || *components == PixelComponents::RGB);
    if (!renderable) {
      // A copy, because reading the components may end the depth's string.
      const std::string depthName(dst.pixelDepth());
      message(suites(), effect.handle(), kOfxMessageError, "cppgain.format",
              openfx::format("cannot render {} {} images", depthName, dst.components()));
      return kOfxStatErrImageFormat;
    }
    const int nComps = channelCount(*components);

    // Work through the render window in bands so progress and the host's abort
    // flag are checked on this thread, between multiThread calls.
    Progress progress(effect.handle(), "C++ Gain", suites(), "cppgain.render");
    constexpr int kBands = 4;
    const int height = window.y2 - window.y1;
    for (int band = 0; band < kBands && height > 0; ++band) {
      const int y0 = window.y1 + band * height / kBands;
      const int y1 = window.y1 + (band + 1) * height / kBands;
      multiThread(suites(), 0, [&](unsigned index, unsigned count) {
        const int first = y0 + static_cast<int>(index);
        const int step = static_cast<int>(count);
        switch (*depth) {
          case PixelDepth::Byte:
            gainRows<std::uint8_t>(src, dst, window, nComps, adj, 255.0, first, y1, step);
            break;
          case PixelDepth::Short:
            gainRows<std::uint16_t>(src, dst, window, nComps, adj, 65535.0, first, y1,
                                    step);
            break;
          case PixelDepth::Float:
            gainRows<float>(src, dst, window, nComps, adj, 1.0, first, y1, step);
            break;
          case PixelDepth::Half:
          case PixelDepth::None:
            break;  // refused above
        }
      });
      if (!progress.update(static_cast<double>(band + 1) / kBands) || effect.abort())
        return kOfxStatFailed;
    }
    return kOfxStatOK;
  }

 private:
  // Hides whichever gain control the mode doesn't use. common() gives access to
  // the properties that every parameter has, whatever the parameter's type.
  static void showGain(ParamSet params) {
    const bool perChannel = params.get<BooleanParam>(kPerChannelParam).getValue();
    params.get<ParamBase>(kGainParam).common().setSecret(!perChannel);
    params.get<ParamBase>(kLevelParam).common().setSecret(perChannel);
  }

  // The parameters' names, as describeInContext defines them.
  std::vector<std::string> paramNames_;
};

using Entry = PluginEntry<GainPlugin>;

}  // namespace

int OfxGetNumberOfPlugins(void) { return Entry::numberOfPlugins(); }

OfxPlugin* OfxGetPlugin(int nth) {
  // For debugging in a host: if CPPGAIN_LOG gives a file, the log goes to that
  // file at debug level, with every action and the status it returned.
  [[maybe_unused]] static const bool logging =
      Logger::logToFileFromEnvironment("CPPGAIN_LOG");
  return Entry::get(nth);
}
