// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

// Dot shows how to draw something at a place in the image, and how to let the user move
// it in the viewer.
//
// Two coordinate systems matter here. Positions and sizes in parameters, overlays and
// regions of definition are canonical: they don't change with the resolution of the
// render, and a circle is as wide as it is high. Images are in pixels. They differ if the
// host renders a small proxy image (the render scale) or if the pixels aren't square (the
// pixel aspect ratio).

#include "dot.h"

#include <ofxImageEffect.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <optional>

#include "../shared/pixelMath.h"
#include "openfx/ofxCoords.h"
#include "openfx/ofxEnums.h"
#include "openfx/plugin/ofxDraw.h"
#include "openfx/plugin/ofxEffect.h"
#include "openfx/plugin/ofxInteract.h"
#include "openfx/plugin/ofxProcessing.h"

namespace ofx = openfx::plugin;
using openfx::Field;
using openfx::PixelDepth;

namespace {

constexpr const char* kRadiusParam = "radius";
constexpr const char* kColourParam = "colour";
constexpr const char* kPositionParam = "position";

////////////////////////////////////////////////////////////////////////////////
// The overlay: a box at the centre of the dot, which the user drags.

// What each overlay keeps while the user drags the box: where on the box the pen went
// down, as an offset from its centre, so that the box doesn't jump to the pen.
struct Drag {
  std::optional<OfxPointD> offset;
};

class DotOverlay : public ofx::InteractPlugin<DotOverlay, Drag> {
 protected:
  OfxStatus createInstance(ofx::Interact& interact) override {
    // The host draws the overlay again when this parameter changes.
    interact.slaveToParam(kPositionParam);
    return kOfxStatOK;
  }

  OfxStatus draw(ofx::Interact& interact, ofx::ActionArgs& args) override {
    const auto in = args.as<ofx::propsets::InteractActionDraw_InArgs>();
    const OfxPointD centre = position(interact).getValueAtTime(in.time());
    const OfxPointD half = halfSize(in.pixelScale());
    const std::array<OfxPointD, 4> corners{{{centre.x - half.x, centre.y - half.y},
                                            {centre.x + half.x, centre.y - half.y},
                                            {centre.x + half.x, centre.y + half.y},
                                            {centre.x - half.x, centre.y + half.y}}};
    ofx::Draw draw(args, suites());
    draw.setColour(draw.getColour(state(interact).offset
                                      ? kOfxStandardColourOverlaySelected
                                      : kOfxStandardColourOverlayActive));
    draw.drawLineLoop(corners);
    return kOfxStatOK;
  }

  // A pen action returns kOfxStatOK if the overlay used it. Otherwise, the host can use
  // it, for example to pan the view.
  OfxStatus penDown(ofx::Interact& interact, ofx::ActionArgs& args) override {
    const auto in = args.as<ofx::PenArgs>();
    const OfxPointD pen = in.penPosition();
    const OfxPointD centre = position(interact).getValueAtTime(in.time());
    const OfxPointD half = halfSize(in.pixelScale());
    const OfxPointD offset{pen.x - centre.x, pen.y - centre.y};
    if (std::abs(offset.x) > half.x || std::abs(offset.y) > half.y)
      return kOfxStatReplyDefault;
    state(interact).offset = offset;
    interact.redraw();
    return kOfxStatOK;
  }

  OfxStatus penMotion(ofx::Interact& interact, ofx::ActionArgs& args) override {
    const std::optional<OfxPointD> offset = state(interact).offset;
    if (!offset)
      return kOfxStatReplyDefault;
    const auto in = args.as<ofx::PenArgs>();
    const OfxPointD pen = in.penPosition();
    // setAt() sets a keyframe only if the parameter is already animated.
    ofx::setAt(position(interact), in.time(),
               OfxPointD{pen.x - offset->x, pen.y - offset->y});
    return kOfxStatOK;
  }

  OfxStatus penUp(ofx::Interact& interact, ofx::ActionArgs&) override {
    if (!state(interact).offset)
      return kOfxStatReplyDefault;
    state(interact).offset.reset();
    interact.redraw();
    return kOfxStatOK;
  }

 private:
  static ofx::Double2DParam position(const ofx::Interact& interact) {
    return interact.effect().params().get<ofx::Double2DParam>(kPositionParam);
  }

  // Half the size of the box, in canonical coordinates. The pixel scale is the size of a
  // screen pixel, so the box is 20 screen pixels wide however far the user zooms in.
  static OfxPointD halfSize(OfxPointD pixelScale) {
    return {10 * pixelScale.x, 10 * pixelScale.y};
  }
};

////////////////////////////////////////////////////////////////////////////////
// Rendering

// The dot, in canonical coordinates, with a premultiplied colour.
struct Dot {
  OfxPointD centre;
  double radius;
  std::array<float, 4> colour;
};

// How the pixels of an image are arranged in canonical coordinates.
struct PixelGrid {
  OfxPointD renderScale;
  double pixelAspectRatio;
  Field field;  // the one that the image holds, if it holds only one

  // The centre of pixel (x, y), in canonical coordinates.
  OfxPointD canonicalCentre(int x, int y) const {
    // One field of an interlaced frame has every second line of it.
    const int line = field == Field::Lower   ? 2 * y
                     : field == Field::Upper ? 2 * y + 1
                                             : y;
    return openfx::toCanonical(OfxPointD{x + 0.5, line + 0.5}, renderScale,
                               pixelAspectRatio);
  }
};

template <class PIX>
bool drawDot(const ofx::PixelProcessor& processor, const OfxRectI& window,
             const ofx::Image& dst, const PixelGrid& grid, const Dot& dot) {
  return processor.forEachPixel<PIX, 4>(
      window,
      [=](int x, int y, PIX* out) {
        const OfxPointD point = grid.canonicalCentre(x, y);
        const double dx = point.x - dot.centre.x;
        const double dy = point.y - dot.centre.y;
        // The dot is solid at its centre and fades to nothing at its radius.
        const double distance = (dx * dx + dy * dy) / (dot.radius * dot.radius);
        const float level = distance < 1 ? static_cast<float>(1 - distance) : 0.0f;
        for (int c = 0; c < 4; ++c)
          out[c] =
              examples::toComponent<PIX>(level * dot.colour[c] * examples::kWhite<PIX>);
      },
      dst.pixels());
}

Dot dotAt(const ofx::ImageEffect& effect, OfxTime time) {
  const ofx::ParamSet params = effect.params();
  const OfxRGBAColourD colour =
      params.get<ofx::RGBAParam>(kColourParam).getValueAtTime(time);
  return {
      params.get<ofx::Double2DParam>(kPositionParam).getValueAtTime(time),
      params.get<ofx::DoubleParam>(kRadiusParam).getValueAtTime(time),
      {static_cast<float>(colour.r * colour.a), static_cast<float>(colour.g * colour.a),
       static_cast<float>(colour.b * colour.a), static_cast<float>(colour.a)}};
}

}  // namespace

OfxStatus DotPlugin::describe(ImageEffect& effect) {
  effect.descriptor()
      .setLabel("C++ Dot")
      .setGrouping("OFX Example (C++)")
      .setSupportedContexts(
          {kOfxImageEffectContextGenerator, kOfxImageEffectContextGeneral})
      .setSupportedPixelDepths({kOfxBitDepthByte, kOfxBitDepthShort, kOfxBitDepthFloat})
      .setRenderThreadSafety(kOfxImageEffectRenderFullySafe)
      .setHostFrameThreading(false)
      // The overlay draws with the Draw suite, from OFX 1.5. On an older host, soft()
      // makes this do nothing, and the effect works without the overlay.
      .soft()
      .setOverlayInteractV2(DotOverlay::entryPoint(suites()));
  return kOfxStatOK;
}

OfxStatus DotPlugin::describeInContext(ImageEffect& effect, std::string_view) {
  effect.defineClip(kOfxImageEffectOutputClipName)
      .setSupportedComponents({kOfxImageComponentRGBA})
      // Render one field at a time, as an image of half the height.
      .setFieldExtraction(kOfxImageFieldSingle);

  ofx::ParamSet params = effect.params();
  // The double types tell the host what the numbers mean. For a position, it can show a
  // control in the viewer. The defaults are fractions of the project's size, since the
  // plugin doesn't know that size yet.
  params.defineDouble2D(kPositionParam)
      .setLabel("Position")
      .setHint("The centre of the dot")
      .setDoubleType(kOfxParamDoubleTypeXYAbsolute)
      .setDefaultCoordinateSystem(kOfxParamCoordinatesNormalised)
      .setDefaultValue({0.5, 0.5});
  params.defineDouble(kRadiusParam)
      .setLabel("Radius")
      .setHint("The distance from the centre of the dot to its edge")
      .setDoubleType(kOfxParamDoubleTypeX)
      .setDefaultCoordinateSystem(kOfxParamCoordinatesNormalised)
      .setDefaultValue(0.1)
      .setMin(0);
  params.defineRGBA(kColourParam)
      .setLabel("Colour")
      .setHint("The colour of the dot")
      .setDefaultValue({1, 1, 1, 1});
  return kOfxStatOK;
}

OfxStatus DotPlugin::getClipPreferences(ImageEffect&, ActionArgs& out) {
  out.as<ofx::ClipPreferencesOutArgs>()
      .setClipComponents(kOfxImageEffectOutputClipName, kOfxImageComponentRGBA)
      .setPreMultiplication(kOfxImagePreMultiplied);
  return kOfxStatOK;
}

// The dot has no pixels outside the square around it, so the host doesn't have to render
// the rest of the frame.
OfxStatus DotPlugin::getRegionOfDefinition(ImageEffect& effect, ActionArgs& in,
                                           ActionArgs& out) {
  const OfxTime time =
      in.as<ofx::propsets::ImageEffectActionGetRegionOfDefinition_InArgs>().time();
  const Dot dot = dotAt(effect, time);
  out.as<ofx::propsets::ImageEffectActionGetRegionOfDefinition_OutArgs>()
      .setRegionOfDefinition({dot.centre.x - dot.radius, dot.centre.y - dot.radius,
                              dot.centre.x + dot.radius, dot.centre.y + dot.radius});
  return kOfxStatOK;
}

OfxStatus DotPlugin::render(ImageEffect& effect, ActionArgs& args) {
  const auto in = args.as<ofx::propsets::ImageEffectActionRender_InArgs>();
  const OfxTime time = in.time();
  const ofx::Image dst = effect.clip(kOfxImageEffectOutputClipName).getImage(time);
  if (!dst)
    return kOfxStatFailed;

  const PixelGrid grid{in.renderScale(), dst.pixelAspectRatio(),
                       dst.fieldEnum().value_or(Field::None)};
  const auto run = [&](auto pixels) {
    return pixels(ofx::PixelProcessor(suites(), effect), in.renderWindow(), dst, grid,
                  dotAt(effect, time))
               ? kOfxStatOK
               : kOfxStatFailed;
  };
  switch (dst.depthEnum().value_or(PixelDepth::None)) {
    case PixelDepth::Byte:
      return run(drawDot<std::uint8_t>);
    case PixelDepth::Short:
      return run(drawDot<std::uint16_t>);
    case PixelDepth::Float:
      return run(drawDot<float>);
    default:
      return kOfxStatErrImageFormat;
  }
}
