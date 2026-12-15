// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include <ofxCore.h>
#include <ofxPixels.h>

#include "ofxExceptions.h"
#include "ofxVisibility.h"

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

OPENFX_HIDDEN_BEGIN

namespace openfx {

// The value of a 3D parameter. The C API passes the three values separately, and
// defines no struct for them.
struct Ofx3DPointD {
  double x, y, z;
};
struct Ofx3DPointI {
  int x, y, z;
};

// The GetClipPreferences out-args carry three properties per clip whose names
// are the clip's name appended to a fixed prefix (see
// kOfxImageEffectActionGetClipPreferences).
inline std::string clipPrefComponentsProp(std::string_view clipName) {
  return "OfxImageClipPropComponents_" + std::string(clipName);
}
inline std::string clipPrefDepthProp(std::string_view clipName) {
  return "OfxImageClipPropDepth_" + std::string(clipName);
}
inline std::string clipPrefPARProp(std::string_view clipName) {
  return "OfxImageClipPropPAR_" + std::string(clipName);
}
// A fourth property, added in OFX 1.5, gives the colourspaces the plugin would
// prefer for this clip.
inline std::string clipPrefColourspacesProp(std::string_view clipName) {
  return "OfxImageClipPropPreferredColourspaces_" + std::string(clipName);
}

// The GetRegionsOfInterest and GetFramesNeeded out-args are named the same way:
// one property per clip, giving the region the plugin needs of that clip, and
// the frame ranges it needs from that clip (see those actions).
inline std::string clipRoIProp(std::string_view clipName) {
  return "OfxImageClipPropRoI_" + std::string(clipName);
}
inline std::string clipFrameRangeProp(std::string_view clipName) {
  return "OfxImageClipPropFrameRange_" + std::string(clipName);
}

// A colourspace value may refer to another clip's colourspace as
// "OfxColourspace_<clip>" (see kOfxImageClipPropColourspace). These functions build
// that reference, and extract the clip name from it.
inline std::string clipColourspaceRef(std::string_view clipName) {
  return "OfxColourspace_" + std::string(clipName);
}
inline std::optional<std::string_view> clipColourspaceRefTarget(std::string_view value) {
  constexpr std::string_view kPrefix = "OfxColourspace_";
  if (value.substr(0, kPrefix.size()) != kPrefix)
    return std::nullopt;
  return value.substr(kPrefix.size());
}

namespace detail {

// The structs that a property's values, or a parameter's value, may form, each
// with the type and number of its members. A struct's members take the values in
// order.
template <typename S>
struct ValueStruct {
  static constexpr int size = 0;
};
template <typename T, int N>
struct ValueStructOf {
  using type = T;
  static constexpr int size = N;
};
template <>
struct ValueStruct<OfxPointD> : ValueStructOf<double, 2> {};
template <>
struct ValueStruct<OfxPointI> : ValueStructOf<int, 2> {};
template <>
struct ValueStruct<OfxRangeD> : ValueStructOf<double, 2> {};
template <>
struct ValueStruct<OfxRangeI> : ValueStructOf<int, 2> {};
template <>
struct ValueStruct<OfxRectD> : ValueStructOf<double, 4> {};
template <>
struct ValueStruct<OfxRectI> : ValueStructOf<int, 4> {};
template <>
struct ValueStruct<OfxRGBColourD> : ValueStructOf<double, 3> {};
template <>
struct ValueStruct<OfxRGBAColourD> : ValueStructOf<double, 4> {};
template <>
struct ValueStruct<Ofx3DPointD> : ValueStructOf<double, 3> {};
template <>
struct ValueStruct<Ofx3DPointI> : ValueStructOf<int, 3> {};

// A struct from the first of a container's values, converted to the struct's
// member type.
template <typename S, typename Container, size_t... I>
S toStruct(const Container& values, std::index_sequence<I...>) {
  using T = typename ValueStruct<S>::type;
  return S{static_cast<T>(values[I])...};
}
template <typename S, typename Container>
S toStruct(const Container& values) {
  return toStruct<S>(values, std::make_index_sequence<ValueStruct<S>::size>());
}

// A struct's members as an array.
template <typename S>
auto toArray(const S& s) {
  using T = typename ValueStruct<S>::type;
  constexpr int size = ValueStruct<S>::size;
  if constexpr (size == 2) {
    const auto& [a, b] = s;
    return std::array<T, 2>{a, b};
  } else if constexpr (size == 3) {
    const auto& [a, b, c] = s;
    return std::array<T, 3>{a, b, c};
  } else {
    static_assert(size == 4, "Not a struct of a property's values");
    const auto& [a, b, c, d] = s;
    return std::array<T, 4>{a, b, c, d};
  }
}

// A struct from a container, which must have at least as many values.
template <typename Result, typename Container>
Result toOfx(const Container& container) {
  if (container.size() < static_cast<size_t>(ValueStruct<Result>::size))
    throw OfxException(kOfxStatErrValue, "Container has too few elements");
  return toStruct<Result>(container);
}
}  // namespace detail

// Integer type functions - use std::remove_reference_t to handle references properly
template <typename Container>
auto toOfxRectI(const Container& c)
    -> std::enable_if_t<std::is_integral_v<std::remove_reference_t<decltype(c[0])>>,
                        OfxRectI> {
  return detail::toOfx<OfxRectI>(c);
}

template <typename Container>
auto toOfxPointI(const Container& c)
    -> std::enable_if_t<std::is_integral_v<std::remove_reference_t<decltype(c[0])>>,
                        OfxPointI> {
  return detail::toOfx<OfxPointI>(c);
}

// Floating-point type functions
template <typename Container>
auto toOfxRectD(const Container& c)
    -> std::enable_if_t<std::is_floating_point_v<std::remove_reference_t<decltype(c[0])>>,
                        OfxRectD> {
  return detail::toOfx<OfxRectD>(c);
}

template <typename Container>
auto toOfxPointD(const Container& c)
    -> std::enable_if_t<std::is_floating_point_v<std::remove_reference_t<decltype(c[0])>>,
                        OfxPointD> {
  return detail::toOfx<OfxPointD>(c);
}
}  // namespace openfx

OPENFX_HIDDEN_END
