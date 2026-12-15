// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause
#pragma once

// The host side of the OFX 1.5 draw suite: DrawContext, which is the object
// behind OfxDrawContextHandle, and an OfxDrawSuiteV1 implemented on DrawContext.
//
// DrawContext is the contract a host implements to support the suite. It is
// not a drawing engine. DrawContext validates every call against the
// specification (open only for the duration of one Draw action, null and count
// checks on points, the stipple range), and tracks the colour, line width and
// stipple state for the host to read back. It passes the host-specific work
// to virtual functions, which a real host overrides with its own renderer and
// theme. That work is putting a colour or a primitive on screen, and taking
// getColour's colours from the host's palette. TestHost's RecordingDrawContext
// (TestHost/src/DrawRecorder.h) is an example. TestHost has no display, so
// RecordingDrawContext appends each call to a list that a test can inspect,
// print or rasterise instead.
//
// The object behind OfxDrawContextHandle is a DrawContext. A DrawContext is open
// only for the duration of one Draw action, because the specification has every
// entry point fail outside kOfxInteractActionDraw. So the host opens the context
// before the action and closes it afterwards, as host/ofxInteract.h does.

#include <ofxCore.h>
#include <ofxDrawSuite.h>
#include <ofxPixels.h>

#include "openfx/ofxExceptions.h"
#include "openfx/ofxVisibility.h"

OPENFX_HIDDEN_BEGIN

namespace openfx::host {

inline bool isStandardColour(int which) {
  return which >= kOfxStandardColourOverlayBackground &&
         which <= kOfxStandardColourOverlayText;
}

// The object behind OfxDrawContextHandle. This base class implements the rules
// from the specification: it refuses calls while closed, validates arguments,
// and keeps the current colour, line width and stipple state. It calls a pure
// virtual function for each piece of work that is up to the host: how a colour
// or a primitive actually reaches the screen, and what the standard palette is.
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

OPENFX_HIDDEN_END
