// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

// The colour management vocabulary of OFX 1.5 (ofxColour.h). The styles come from
// the property metadata. The colourspaces and roles of the native config are in
// kColourspaces, which is generated from the config header, along with the style of
// each colourspace.

#include <ofxColour.h>

#include "openfx/ofxColourspaceList.h"
#include "openfx/ofxPropsMetadata.h"

#include <cstddef>
#include <optional>
#include <string_view>

namespace openfx {

// The values of kOfxImageEffectPropColourManagementStyle, in the order the
// specification lists them, which is increasing: OCIO > Full > Core > Basic.
enum class ColourManagementStyle { None, Basic, Core, Full, OCIO };

namespace detail {
inline constexpr auto& kStyleNames =
    prop_enum_values::OfxImageEffectPropColourManagementStyle;
static_assert(
    kStyleNames.size() == std::size_t(ColourManagementStyle::OCIO) + 1 &&
        std::string_view(kStyleNames[std::size_t(ColourManagementStyle::OCIO)]) ==
            kOfxImageEffectColourManagementOCIO,
    "ColourManagementStyle must list the property's values in order");
}  // namespace detail

constexpr const char* colourManagementStyleName(ColourManagementStyle style) {
  return detail::kStyleNames[std::size_t(style)];
}

inline std::optional<ColourManagementStyle> colourManagementStyleFromName(
    std::string_view name) {
  for (std::size_t i = 0; i < detail::kStyleNames.size(); ++i)
    if (name == detail::kStyleNames[i])
      return ColourManagementStyle(i);
  return std::nullopt;
}

// The least capable style in which a colourspace or role may be used.
constexpr ColourManagementStyle colourspaceStyle(const ColourspaceInfo& info) {
  return info.isBasic  ? ColourManagementStyle::Basic
         : info.isCore ? ColourManagementStyle::Core
                       : ColourManagementStyle::Full;
}

inline const ColourspaceInfo* findColourspace(std::string_view name) {
  for (const ColourspaceInfo& info : kColourspaces)
    if (name == info.name)
      return &info;
  return nullptr;
}

// Whether a colourspace identifier may be used under a colour management style.
// An identifier that isn't in the native config is allowed only in the OCIO style,
// where the host's own config defines the colourspaces.
inline bool colourspaceAllowedIn(std::string_view name, ColourManagementStyle style) {
  const ColourspaceInfo* info = findColourspace(name);
  return info ? colourspaceStyle(*info) <= style : style == ColourManagementStyle::OCIO;
}

// The basic colourspace that stands for the given colourspace. A basic colourspace
// stands for any colourspace with the same encoding and reference space, so this is
// the colourspace to use when only the basic style is in use. Returns null for a
// colourspace with no encoding, and for any name that isn't in the native config.
inline const char* basicColourspaceFor(std::string_view name) {
  const ColourspaceInfo* info = findColourspace(name);
  if (!info || *info->encoding == '\0')
    return nullptr;
  for (const ColourspaceInfo& basic : kColourspaces)
    if (basic.isBasic && std::string_view(basic.encoding) == info->encoding)
      return basic.name;
  return nullptr;
}

}  // namespace openfx
