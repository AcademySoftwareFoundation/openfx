// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause
#pragma once

// The host side of the OFX 1.5 draw suite: an OfxDrawSuiteV1, and DrawContext, the
// class that implements it. An OfxDrawContextHandle points to a DrawContext.
//
// DrawContext checks every call against the specification, and keeps the current
// colour, line width and stipple. It doesn't draw anything itself. To support the
// suite, derive from it and implement its virtual functions, which draw each
// primitive and return the colours of the host's palette. For an example, see
// RecordingDrawContext in TestHost/src/DrawRecorder.h, which adds each call to a list
// that a test can inspect, print or rasterise.
//
// The specification says that every call fails outside kOfxInteractActionDraw. So the
// host opens a DrawContext just before the action and closes it afterwards, as
// host/ofxInteract.h does.

#include <ofxCore.h>
#include <ofxDrawSuite.h>
#include <ofxPixels.h>

#include "openfx/ofxExceptions.h"

namespace openfx::host {

inline bool isStandardColour(int which) {
  return which >= kOfxStandardColourOverlayBackground &&
         which <= kOfxStandardColourOverlayText;
}

// A draw context. This base class implements the specification's rules: calls fail
// while it is closed, arguments are checked, and it keeps the current colour, line
// width and stipple. A derived class implements the pure virtual functions, which
// draw to the screen and return the colours of the standard palette.
class DrawContext {
 public:
  DrawContext() = default;
  virtual ~DrawContext() = default;

  DrawContext(const DrawContext&) = delete;
  DrawContext& operator=(const DrawContext&) = delete;

  OfxDrawContextHandle handle() const {
    return reinterpret_cast<OfxDrawContextHandle>(const_cast<DrawContext*>(this));
  }
  static DrawContext* from(OfxDrawContextHandle h) {
    return reinterpret_cast<DrawContext*>(h);
  }

  // Open the context for the duration of one Draw action. As the specification
  // requires, the suite refuses calls made outside a Draw action. Opening
  // resets the state.
  void open() {
    colour_ = {1, 1, 1, 1};
    lineWidth_ = 0;
    stipple_ = kOfxDrawLineStipplePatternSolid;
    open_ = true;
    onOpen();
  }
  void close() { open_ = false; }
  bool isOpen() const { return open_; }

  const OfxRGBAColourF& colour() const { return colour_; }
  float lineWidth() const { return lineWidth_; }
  OfxDrawLineStipplePattern stipple() const { return stipple_; }

  // The host's palette for OfxDrawSuiteV1::getColour. This function may throw,
  // and the suite then returns a status to the plugin instead (see below).
  virtual OfxRGBAColourF standardColour(OfxStandardColour which) const = 0;

  // --- The suite's entry points, as member functions --------------------

  OfxStatus setColour(const OfxRGBAColourF& c) {
    if (!open_)
      return kOfxStatFailed;
    colour_ = c;
    onSetColour(c);
    return kOfxStatOK;
  }

  OfxStatus setLineWidth(float width) {
    if (!open_)
      return kOfxStatFailed;
    lineWidth_ = width;
    onSetLineWidth(width);
    return kOfxStatOK;
  }

  OfxStatus setLineStipple(OfxDrawLineStipplePattern pattern) {
    if (!open_)
      return kOfxStatFailed;
    if (pattern < kOfxDrawLineStipplePatternSolid ||
        pattern > kOfxDrawLineStipplePatternDotDash)
      return kOfxStatErrValue;
    stipple_ = pattern;
    onSetLineStipple(pattern);
    return kOfxStatOK;
  }

  OfxStatus draw(OfxDrawPrimitive primitive, const OfxPointD* points, int count) {
    if (!open_)
      return kOfxStatFailed;
    const int least = minimumPoints(primitive);
    if (least == 0 || !points || count < least)
      return kOfxStatErrValue;
    if (primitive == kOfxDrawPrimitiveLines && count % 2 != 0)
      return kOfxStatErrValue;
    onDraw(primitive, points, count);
    return kOfxStatOK;
  }

  OfxStatus drawText(const char* text, const OfxPointD* pos, int alignment) {
    if (!open_)
      return kOfxStatFailed;
    if (!text || !pos)
      return kOfxStatErrValue;
    onDrawText(text, *pos, alignment);
    return kOfxStatOK;
  }

 protected:
  // Called after open() has reset the state. A host that keeps its own record
  // for each action overrides this to clear that record.
  virtual void onOpen() {}

  // The host's side of each suite entry point, called after the call has been
  // validated. Each of these may throw. The suite entry point catches the
  // exception and returns a status to the plugin instead: the code of an
  // openfx::OfxException, kOfxStatErrMemory for std::bad_alloc, and
  // kOfxStatFailed for anything else. The member functions above pass the
  // exception on to a host that calls them directly.
  virtual void onSetColour(const OfxRGBAColourF& c) = 0;
  virtual void onSetLineWidth(float width) = 0;
  virtual void onSetLineStipple(OfxDrawLineStipplePattern pattern) = 0;
  virtual void onDraw(OfxDrawPrimitive primitive, const OfxPointD* points, int count) = 0;
  virtual void onDrawText(const char* text, const OfxPointD& pos, int alignment) = 0;

 private:
  // The minimum number of points for a primitive, or 0 for a value that is not
  // a primitive at all.
  static int minimumPoints(OfxDrawPrimitive primitive) {
    switch (primitive) {
      case kOfxDrawPrimitiveLines:
      case kOfxDrawPrimitiveLineStrip:
      case kOfxDrawPrimitiveLineLoop:
      case kOfxDrawPrimitiveRectangle:
      case kOfxDrawPrimitiveEllipse:
        return 2;
      case kOfxDrawPrimitivePolygon:
        return 3;
    }
    return 0;
  }

  OfxRGBAColourF colour_{1, 1, 1, 1};
  float lineWidth_ = 0;
  OfxDrawLineStipplePattern stipple_ = kOfxDrawLineStipplePatternSolid;
  bool open_ = false;
};

// ---------------------------------------------------------------------------
// OfxDrawSuiteV1 over DrawContext
// ---------------------------------------------------------------------------

namespace detail {

// Every entry point runs through callAtCBoundary. The DrawContext virtual
// functions behind the entry points are the host's own code and may throw, and
// the plugin gets a status instead of the exception.

inline OfxStatus drawGetColour(OfxDrawContextHandle context, OfxStandardColour which,
                               OfxRGBAColourF* colour) noexcept {
  return callAtCBoundary([&] {
    DrawContext* ctx = DrawContext::from(context);
    if (!ctx || !colour)
      return kOfxStatErrBadHandle;
    if (!isStandardColour(which))
      return kOfxStatErrValue;
    if (!ctx->isOpen())
      return kOfxStatFailed;
    *colour = ctx->standardColour(which);
    return kOfxStatOK;
  });
}

inline OfxStatus drawSetColour(OfxDrawContextHandle context,
                               const OfxRGBAColourF* colour) noexcept {
  return callAtCBoundary([&] {
    DrawContext* ctx = DrawContext::from(context);
    if (!ctx || !colour)
      return kOfxStatErrBadHandle;
    return ctx->setColour(*colour);
  });
}

inline OfxStatus drawSetLineWidth(OfxDrawContextHandle context, float width) noexcept {
  return callAtCBoundary([&] {
    DrawContext* ctx = DrawContext::from(context);
    return ctx ? ctx->setLineWidth(width) : kOfxStatErrBadHandle;
  });
}

inline OfxStatus drawSetLineStipple(OfxDrawContextHandle context,
                                    OfxDrawLineStipplePattern pattern) noexcept {
  return callAtCBoundary([&] {
    DrawContext* ctx = DrawContext::from(context);
    return ctx ? ctx->setLineStipple(pattern) : kOfxStatErrBadHandle;
  });
}

inline OfxStatus drawDraw(OfxDrawContextHandle context, OfxDrawPrimitive primitive,
                          const OfxPointD* points, int count) noexcept {
  return callAtCBoundary([&] {
    DrawContext* ctx = DrawContext::from(context);
    return ctx ? ctx->draw(primitive, points, count) : kOfxStatErrBadHandle;
  });
}

inline OfxStatus drawDrawText(OfxDrawContextHandle context, const char* text,
                              const OfxPointD* pos, int alignment) noexcept {
  return callAtCBoundary([&] {
    DrawContext* ctx = DrawContext::from(context);
    return ctx ? ctx->drawText(text, pos, alignment) : kOfxStatErrBadHandle;
  });
}

}  // namespace detail

// The draw suite implemented on DrawContext. Each call is validated against
// the specification here, then passed to the host's own implementation.
inline const OfxDrawSuiteV1* drawSuite() {
  static const OfxDrawSuiteV1 kSuite = {
      detail::drawGetColour,      detail::drawSetColour, detail::drawSetLineWidth,
      detail::drawSetLineStipple, detail::drawDraw,      detail::drawDrawText,
  };
  return &kSuite;
}

}  // namespace openfx::host
