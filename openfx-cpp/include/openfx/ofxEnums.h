// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

// Enums for string properties whose values the specification lists, other than
// the pixel formats in ofxPixels.h: an effect's context, the fields of an
// interlaced image, and the reason for an InstanceChanged action. As in
// ofxPixels.h, <name>Name() gives the property value for an enum, and
// <name>FromName() the enum for a property value, or nothing for a value the
// enum doesn't cover. An enum holds no host string, so it stays valid however
// long a plugin keeps it.

#include <ofxCore.h>
#include <ofxImageEffect.h>

#include <optional>
#include <string_view>

namespace openfx {

// kOfxImageEffectPropContext.
enum class Context { Generator, Filter, Transition, Paint, General, Retimer };

// The values of kOfxImagePropField, kOfxImageEffectPropFieldToRender,
// kOfxImageClipPropFieldOrder and kOfxImageClipPropFieldExtraction. Each
// property takes some of them: a field order is None, Lower or Upper.
enum class Field { None, Both, Lower, Upper, Single, Doubled };

// kOfxPropChangeReason.
enum class ChangeReason { UserEdited, PluginEdited, Time };

constexpr const char* contextName(Context c) {
  switch (c) {
    case Context::Generator:
      return kOfxImageEffectContextGenerator;
    case Context::Filter:
      return kOfxImageEffectContextFilter;
    case Context::Transition:
      return kOfxImageEffectContextTransition;
    case Context::Paint:
      return kOfxImageEffectContextPaint;
    case Context::General:
      return kOfxImageEffectContextGeneral;
    case Context::Retimer:
      return kOfxImageEffectContextRetimer;
  }
  return kOfxImageEffectContextGeneral;
}

constexpr const char* fieldName(Field f) {
  switch (f) {
    case Field::None:
      return kOfxImageFieldNone;
    case Field::Both:
      return kOfxImageFieldBoth;
    case Field::Lower:
      return kOfxImageFieldLower;
    case Field::Upper:
      return kOfxImageFieldUpper;
    case Field::Single:
      return kOfxImageFieldSingle;
    case Field::Doubled:
      return kOfxImageFieldDoubled;
  }
  return kOfxImageFieldNone;
}

constexpr const char* changeReasonName(ChangeReason r) {
  switch (r) {
    case ChangeReason::UserEdited:
      return kOfxChangeUserEdited;
    case ChangeReason::PluginEdited:
      return kOfxChangePluginEdited;
    case ChangeReason::Time:
      return kOfxChangeTime;
  }
  return kOfxChangeUserEdited;
}

inline std::optional<Context> contextFromName(std::string_view name) {
  for (Context c : {Context::Generator, Context::Filter, Context::Transition,
                    Context::Paint, Context::General, Context::Retimer})
    if (name == contextName(c))
      return c;
  return std::nullopt;
}

inline std::optional<Field> fieldFromName(std::string_view name) {
  for (Field f : {Field::None, Field::Both, Field::Lower, Field::Upper, Field::Single,
                  Field::Doubled})
    if (name == fieldName(f))
      return f;
  return std::nullopt;
}

inline std::optional<ChangeReason> changeReasonFromName(std::string_view name) {
  for (ChangeReason r :
       {ChangeReason::UserEdited, ChangeReason::PluginEdited, ChangeReason::Time})
    if (name == changeReasonName(r))
      return r;
  return std::nullopt;
}

}  // namespace openfx
