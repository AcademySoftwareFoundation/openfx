// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

// Conversions between canonical and pixel coordinates, and rectangle
// arithmetic. The conversions use the formula from the coordinate systems
// section of the specification, X' = X * SX / PAR and Y' = Y * SY, where SX and
// SY are the render scale and PAR is the pixel aspect ratio. An edge at
// kOfxFlagInfiniteMin or kOfxFlagInfiniteMax stays infinite.
//
// Empty rectangles give the results that openfx-supportext's ofxsCoords.h
// gives, so a plugin ported from it keeps its behaviour: converting an empty
// rectangle gives an empty one at the origin, and so does intersecting two
// rectangles that are apart.

#include <ofxCore.h>

#include <algorithm>
#include <climits>
#include <cmath>

#include "openfx/ofxVisibility.h"

OPENFX_HIDDEN_BEGIN

namespace openfx {

namespace detail {

inline bool isInfiniteEdge(double edge) {
  return edge <= kOfxFlagInfiniteMin || edge >= kOfxFlagInfiniteMax;
}

// A pixel edge from a scaled canonical one, rounded with `round` and clamped to
// the int range.
template <typename Round>
int pixelEdge(double canonical, double scale, Round round) {
  if (isInfiniteEdge(canonical))
    return canonical < 0 ? kOfxFlagInfiniteMin : kOfxFlagInfiniteMax;
  const double pixel = round(canonical * scale);
  return pixel <= INT_MIN   ? INT_MIN
         : pixel >= INT_MAX ? INT_MAX
                            : static_cast<int>(pixel);
}

inline double canonicalEdge(int pixel, double scale) {
  if (pixel == kOfxFlagInfiniteMin || pixel == kOfxFlagInfiniteMax)
    return pixel;
  return pixel / scale;
}

}  // namespace detail

// A point in canonical coordinates in pixel coordinates, and back.
inline OfxPointD toPixel(OfxPointD canonical, OfxPointD renderScale, double par) {
  return {canonical.x * renderScale.x / par, canonical.y * renderScale.y};
}
inline OfxPointD toCanonical(OfxPointD pixel, OfxPointD renderScale, double par) {
  return {pixel.x * par / renderScale.x, pixel.y / renderScale.y};
}

// Whether a rectangle covers no area.
inline bool isEmpty(const OfxRectD& r) { return r.x2 <= r.x1 || r.y2 <= r.y1; }
inline bool isEmpty(const OfxRectI& r) { return r.x2 <= r.x1 || r.y2 <= r.y1; }

// The smallest pixel rectangle that covers a canonical one: its edges are
// rounded outwards. An empty rectangle gives {0, 0, 0, 0}.
inline OfxRectI toPixelEnclosing(const OfxRectD& canonical, OfxPointD renderScale,
                                 double par) {
  if (isEmpty(canonical))
    return {};
  const double sx = renderScale.x / par;
  const double sy = renderScale.y;
  const auto down = [](double v) { return std::floor(v); };
  const auto up = [](double v) { return std::ceil(v); };
  return {detail::pixelEdge(canonical.x1, sx, down),
          detail::pixelEdge(canonical.y1, sy, down),
          detail::pixelEdge(canonical.x2, sx, up),
          detail::pixelEdge(canonical.y2, sy, up)};
}

// A pixel rectangle in canonical coordinates. An empty rectangle gives
// {0, 0, 0, 0}.
inline OfxRectD toCanonical(const OfxRectI& pixel, OfxPointD renderScale, double par) {
  if (isEmpty(pixel))
    return {};
  const double sx = renderScale.x / par;
  const double sy = renderScale.y;
  return {detail::canonicalEdge(pixel.x1, sx), detail::canonicalEdge(pixel.y1, sy),
          detail::canonicalEdge(pixel.x2, sx), detail::canonicalEdge(pixel.y2, sy)};
}

// The area two rectangles share. Two that meet only along an edge or at a
// corner share an empty rectangle there. An empty rectangle, or two rectangles
// that are apart, give {0, 0, 0, 0}.
template <typename Rect>
Rect intersection(const Rect& a, const Rect& b) {
  const bool apart = a.x1 > b.x2 || b.x1 > a.x2 || a.y1 > b.y2 || b.y1 > a.y2;
  if (isEmpty(a) || isEmpty(b) || apart)
    return Rect{};
  return {std::max(a.x1, b.x1), std::max(a.y1, b.y1), std::min(a.x2, b.x2),
          std::min(a.y2, b.y2)};
}

// The smallest rectangle that covers both. An empty rectangle covers nothing,
// so the result is then the other one.
template <typename Rect>
Rect boundingBox(const Rect& a, const Rect& b) {
  if (isEmpty(a))
    return b;
  if (isEmpty(b))
    return a;
  return {std::min(a.x1, b.x1), std::min(a.y1, b.y1), std::max(a.x2, b.x2),
          std::max(a.y2, b.y2)};
}

}  // namespace openfx

OPENFX_HIDDEN_END
