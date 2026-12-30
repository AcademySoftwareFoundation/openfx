// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

// Param types: a plugin to try in a host, with a parameter of every type, arranged on
// three pages. It copies its source, or renders transparent black if it has none. Two of
// its parameters have a custom control in the host's parameter panel. OpenFX has only
// OpenGL for drawing those; for an overlay in the viewer, use the Draw suite as
// gamma-and-dot/dot.cpp does.

#ifdef _WIN32
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#endif

#ifdef __APPLE__
#  include <OpenGL/gl.h>
#else
#  include <GL/gl.h>
#endif

#include <ofxImageEffect.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string_view>
#include <utility>

#include "../shared/pixelMath.h"
#include "openfx/ofxEnums.h"
#include "openfx/plugin/ofxEffect.h"
#include "openfx/plugin/ofxInteract.h"
#include "openfx/plugin/ofxPluginBase.h"
#include "openfx/plugin/ofxProcessing.h"

namespace ofx = openfx::plugin;
using openfx::Context;
using openfx::PixelDepth;

namespace {

////////////////////////////////////////////////////////////////////////////////
// The custom control

enum class HandleState { Idle, Hovered, Dragged };

// A square of colours with a handle that picks one of them: green, red and blue at three
// corners, and black at the fourth.
//
// A control isn't told which parameter it belongs to. So each parameter needs a class of
// its own, which this template makes from the parameter's name.
template <const char* Param>
class ColourSquare : public ofx::InteractPlugin<ColourSquare<Param>, HandleState> {
 protected:
  using ofx::InteractPlugin<ColourSquare<Param>, HandleState>::state;

  OfxStatus createInstance(ofx::Interact& interact) override {
    // The host draws the control again when the parameter changes.
    interact.slaveToParam(Param);
    return kOfxStatOK;
  }

  OfxStatus draw(ofx::Interact& interact, ofx::ActionArgs& args) override {
    const OfxPointD size = sizeOf(interact);
    glBegin(GL_POLYGON);
    glColor3f(0, 1, 0);
    glVertex2d(0, 0);
    glColor3f(1, 0, 0);
    glVertex2d(0, size.y);
    glColor3f(0, 0, 0);
    glVertex2d(size.x, size.y);
    glColor3f(0, 0, 1);
    glVertex2d(size.x, 0);
    glEnd();

    const OfxTime time = args.as<ofx::propsets::InteractActionDraw_InArgs>().time();
    const OfxPointD handle = handleAt(interact, time);
    const float grey = state(interact) == HandleState::Idle ? 1.0f : 0.5f;
    glColor3f(grey, grey, grey);
    glBegin(GL_POLYGON);
    glVertex2d(handle.x - kHalfHandle, handle.y - kHalfHandle);
    glVertex2d(handle.x - kHalfHandle, handle.y + kHalfHandle);
    glVertex2d(handle.x + kHalfHandle, handle.y + kHalfHandle);
    glVertex2d(handle.x + kHalfHandle, handle.y - kHalfHandle);
    glEnd();
    return kOfxStatOK;
  }

  OfxStatus penMotion(ofx::Interact& interact, ofx::ActionArgs& args) override {
    const auto pen = args.as<ofx::PenArgs>();
    if (state(interact) == HandleState::Dragged) {
      ofx::setAt(parameter(interact), pen.time(),
                 colourAt(pen.penPosition(), sizeOf(interact)));
      interact.redraw();
      return kOfxStatOK;
    }
    const HandleState now =
        isOverHandle(interact, pen) ? HandleState::Hovered : HandleState::Idle;
    if (std::exchange(state(interact), now) != now)
      interact.redraw();
    return now == HandleState::Hovered ? kOfxStatOK : kOfxStatReplyDefault;
  }

  OfxStatus penDown(ofx::Interact& interact, ofx::ActionArgs& args) override {
    if (!isOverHandle(interact, args.as<ofx::PenArgs>()))
      return kOfxStatReplyDefault;
    state(interact) = HandleState::Dragged;
    interact.redraw();
    return kOfxStatOK;
  }

  OfxStatus penUp(ofx::Interact& interact, ofx::ActionArgs&) override {
    if (state(interact) != HandleState::Dragged)
      return kOfxStatReplyDefault;
    state(interact) = HandleState::Hovered;
    interact.redraw();
    return kOfxStatOK;
  }

 private:
  static constexpr double kHalfHandle = 5;

  static ofx::RGBParam parameter(const ofx::Interact& interact) {
    return interact.effect().params().template get<ofx::RGBParam>(Param);
  }

  // The size that the host gave the control.
  static OfxPointD sizeOf(const ofx::Interact& interact) {
    return parameter(interact).accessor().interactSize();
  }

  static OfxPointD handleAt(const ofx::Interact& interact, OfxTime time) {
    return positionOf(parameter(interact).getValueAtTime(time), sizeOf(interact));
  }

  static bool isOverHandle(const ofx::Interact& interact, const ofx::PenArgs& pen) {
    const OfxPointD position = pen.penPosition();
    const OfxPointD handle = handleAt(interact, pen.time());
    return std::abs(position.x - handle.x) < kHalfHandle &&
           std::abs(position.y - handle.y) < kHalfHandle;
  }

  static OfxRGBColourD colourAt(OfxPointD position, OfxPointD size) {
    const double x = std::clamp(position.x / size.x, 0.0, 1.0);
    const double y = std::clamp(position.y / size.y, 0.0, 1.0);
    return {(1 - x) * y, (1 - x) * (1 - y), x * (1 - y)};
  }

  // The inverse of colourAt(). A colour that isn't in the square gives the position of
  // one with the same ratios of red and blue to green.
  static OfxPointD positionOf(const OfxRGBColourD& colour, OfxPointD size) {
    const auto share = [](double part, double other) {
      return part + other > 0 ? std::clamp(part / (part + other), 0.0, 1.0) : 0.0;
    };
    return {share(colour.b, colour.g) * size.x, share(colour.r, colour.g) * size.y};
  }
};

////////////////////////////////////////////////////////////////////////////////
// The plugin

constexpr char kColour1Param[] = "rgbCustom1";
constexpr char kColour2Param[] = "rgbCustom2";

struct NumberParam {
  const char* name;
  const char* type;
  double limit;  // the range is from -limit to limit
};

class ParamTypesPlugin : public ofx::ImageEffectPlugin {
 public:
  static constexpr const char* kIdentifier = "org.openeffects.cpp.paramTypes";

 protected:
  OfxStatus describe(ofx::ImageEffect& effect) override {
    effect.descriptor()
        .setLabel("C++ Param Types")
        .setGrouping("OFX Example (C++)")
        .setSupportedContexts({kOfxImageEffectContextGenerator,
                               kOfxImageEffectContextFilter,
                               kOfxImageEffectContextGeneral})
        .setSupportedPixelDepths({kOfxBitDepthByte, kOfxBitDepthShort, kOfxBitDepthFloat})
        .setRenderThreadSafety(kOfxImageEffectRenderFullySafe)
        .setHostFrameThreading(false);
    return kOfxStatOK;
  }

  OfxStatus describeInContext(ofx::ImageEffect& effect,
                              std::string_view context) override {
    if (context != kOfxImageEffectContextGenerator)
      effect.defineClip(kOfxImageEffectSimpleSourceClipName)
          .setSupportedComponents({kOfxImageComponentRGBA})
          .setOptional(context == kOfxImageEffectContextGeneral);
    effect.defineClip(kOfxImageEffectOutputClipName)
        .setSupportedComponents({kOfxImageComponentRGBA});

    ofx::ParamSet params = effect.params();
    defineBasics(params);
    defineDoubles(params);
    defineStrings(params);

    // A custom parameter holds any string that the plugin likes. It isn't on a page,
    // since the host has no control for it.
    params.defineCustom("custom").setLabel("Custom").setDefaultValue("anything");
    return kOfxStatOK;
  }

  // With no source, the plugin has to choose the output's components.
  OfxStatus getClipPreferences(ofx::ImageEffect& effect, ofx::ActionArgs& out) override {
    if (hasSource(effect))
      return kOfxStatReplyDefault;
    out.as<ofx::ClipPreferencesOutArgs>().setClipComponents(kOfxImageEffectOutputClipName,
                                                            kOfxImageComponentRGBA);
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
  static bool hasSource(const ofx::ImageEffect& effect) {
    return effect.instance().contextEnum() != Context::Generator &&
           effect.clip(kOfxImageEffectSimpleSourceClipName).connected();
  }

  template <class PIX>
  OfxStatus copy(ofx::ImageEffect& effect, ofx::ActionArgs& args, const ofx::Image& dst) {
    const auto in = args.as<ofx::propsets::ImageEffectActionRender_InArgs>();
    ofx::Image src;
    if (hasSource(effect))
      src = effect.clip(kOfxImageEffectSimpleSourceClipName).getImage(in.time());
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

  // A page arranges parameters in columns, for a host with a control panel of a fixed
  // size.
  void defineBasics(ofx::ParamSet& params) {
    auto page = params.definePage("basics");
    page.setLabel("Basics");
    page.appendPageChild(
        params.defineInt("int").setLabel("Int").setRange(-100, 100).setDisplayRange(-100,
                                                                                    100));
    page.appendPageChild(params.defineInt2D("int2D")
                             .setLabel("Int 2D")
                             .setRange(-100, 100)
                             .setDisplayRange(-100, 100));
    page.appendPageChild(params.defineInt3D("int3D")
                             .setLabel("Int 3D")
                             .setRange(-100, 100)
                             .setDisplayRange(-100, 100));

    page.appendPageChild(kOfxParamPageSkipColumn);
    page.appendPageChild(params.defineBoolean("bool").setLabel("Bool"));
    page.appendPageChild(params.defineChoice("choice").setLabel("Choice").setChoiceOption(
        {"One", "Two", "Three"}));
    page.appendPageChild(params.definePushButton("push").setLabel("Push"));

    page.appendPageChild(kOfxParamPageSkipColumn);
    page.appendPageChild(
        params.defineRGB("rgb").setLabel("RGB").setDefaultValue({1, 0.5, 0}));
    page.appendPageChild(
        params.defineRGBA("rgba").setLabel("RGBA").setDefaultValue({0, 0.5, 1, 1}));
    defineColourSquare<kColour1Param>(params, page, "RGB Custom 1", {0.5, 0.5, 0});
    defineColourSquare<kColour2Param>(params, page, "RGB Custom 2", {0, 0.5, 0.5});
  }

  template <const char* Param>
  void defineColourSquare(ofx::ParamSet& params, ofx::propsets::ParamPage& page,
                          const char* label, const OfxRGBColourD& value) {
    page.appendPageChild(params.defineRGB(Param)
                             .setLabel(label)
                             .setDefaultValue(value)
                             .setInteractV1(ColourSquare<Param>::entryPoint(suites()))
                             .setInteractSizeAspect(1)
                             .setInteractMinimumSize({50, 50})
                             .setInteractPreferedSize({100, 100}));
  }

  // The double type tells the host what a number means, so that it can show a suitable
  // control and convert the units.
  static void defineDoubles(ofx::ParamSet& params) {
    auto page = params.definePage("doubles");
    page.setLabel("Doubles");
    const auto define = [&](auto param, const NumberParam& p) {
      page.appendPageChild(param.setLabel(p.name)
                               .setDoubleType(p.type)
                               .setRange(-p.limit, p.limit)
                               .setDisplayRange(-p.limit, p.limit));
    };
    for (const NumberParam& p : {NumberParam{"plain", kOfxParamDoubleTypePlain, 100},
                                 {"angle", kOfxParamDoubleTypeAngle, 180},
                                 {"scale", kOfxParamDoubleTypeScale, 10},
                                 {"time", kOfxParamDoubleTypeTime, 100},
                                 {"absoluteTime", kOfxParamDoubleTypeAbsoluteTime, 1000},
                                 {"x", kOfxParamDoubleTypeX, 1000},
                                 {"y", kOfxParamDoubleTypeY, 1000},
                                 {"xAbsolute", kOfxParamDoubleTypeXAbsolute, 1000},
                                 {"yAbsolute", kOfxParamDoubleTypeYAbsolute, 1000}})
      define(params.defineDouble(p.name), p);

    page.appendPageChild(kOfxParamPageSkipColumn);
    for (const NumberParam& p : {NumberParam{"plain2D", kOfxParamDoubleTypePlain, 100},
                                 {"angle2D", kOfxParamDoubleTypeAngle, 180},
                                 {"scale2D", kOfxParamDoubleTypeScale, 10},
                                 {"xy", kOfxParamDoubleTypeXY, 1000},
                                 {"xyAbsolute", kOfxParamDoubleTypeXYAbsolute, 1000}})
      define(params.defineDouble2D(p.name), p);

    page.appendPageChild(kOfxParamPageSkipColumn);
    for (const NumberParam& p : {NumberParam{"plain3D", kOfxParamDoubleTypePlain, 100},
                                 {"angle3D", kOfxParamDoubleTypeAngle, 180},
                                 {"scale3D", kOfxParamDoubleTypeScale, 10}})
      define(params.defineDouble3D(p.name), p);
  }

  static void defineStrings(ofx::ParamSet& params) {
    auto page = params.definePage("strings");
    page.setLabel("Strings");
    const struct {
      const char* name;
      const char* mode;
    } strings[] = {{"singleLine", kOfxParamStringIsSingleLine},
                   {"multiLine", kOfxParamStringIsMultiLine},
                   {"filePath", kOfxParamStringIsFilePath},
                   {"directoryPath", kOfxParamStringIsDirectoryPath},
                   {"label", kOfxParamStringIsLabel}};
    for (const auto& [name, mode] : strings)
      page.appendPageChild(
          params.defineString(name).setLabel(name).setDefaultValue(name).setStringMode(
              mode));
  }
};

using Entry = ofx::PluginEntry<ParamTypesPlugin>;

}  // namespace

int OfxGetNumberOfPlugins(void) { return Entry::numberOfPlugins(); }
OfxPlugin* OfxGetPlugin(int nth) { return Entry::get(nth); }
