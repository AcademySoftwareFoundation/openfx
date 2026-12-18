// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause
#pragma once

// The generic image effect model that a host works with: the objects behind the
// handles a plugin sees (effect descriptors and instances, clips, images,
// parameters), the image effect and parameter suites implemented on those
// objects, and the action sequences that the specification defines. Everything
// a host decides for itself, such as where pixels live, which formats to
// negotiate, and what a project is, is left to a class derived from
// EffectInstance.

#include <ofxColour.h>
#include <ofxCore.h>
#include <ofxImageEffect.h>
#include <ofxParam.h>

#include <algorithm>
#include <array>
#include <cfloat>
#include <climits>
#include <cmath>
#include <cstdarg>
#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "openfx/host/ofxDefaultSuites.h"  // the default for an effect's current time
#include "openfx/host/ofxPlugin.h"
#include "openfx/host/ofxPropSetAccessors.h"
#include "openfx/host/ofxPropertySet.h"
#include "openfx/ofxExceptions.h"
#include "openfx/ofxLog.h"
#include "openfx/ofxMisc.h"
#include "openfx/ofxPixels.h"
#include "openfx/ofxPropsAccess.h"
#include "openfx/ofxPropsBySet.h"
#include "openfx/ofxStatusStrings.h"

namespace openfx::host {

class EffectBase;
class EffectInstance;
class ParamSet;

// The premultiplication state for a component layout. Only RGBA has an alpha
// channel that the colour channels can be premultiplied by.
inline const char* premultiplicationFor(PixelComponents components) {
  return components == PixelComponents::RGBA ? kOfxImagePreMultiplied : kOfxImageOpaque;
}

// ---------------------------------------------------------------------------
// Parameters
// ---------------------------------------------------------------------------

// One parameter value: the doubles, ints or string, depending on the
// parameter's kind. A bytes parameter's data is also held in the string.
struct ParamValue {
  std::vector<double> doubles;
  std::vector<int> ints;
  std::string str;
};

// One parameter of an effect descriptor or of an instance.
//
// The value store supports animation. A parameter holds a static value and,
// once it has keys, its keys in increasing time order. value(t) interpolates
// the keys as the parameter reference prescribes for the type. The numeric
// types interpolate (the integer types round the result), and the other types
// hold the value of the previous key. A host with a richer animation model,
// such as curves with tangents or expressions, keeps its own store, and
// replaces both the parameter suite and EffectBase::paramSetHandle().
// paramSuite() below explains how.
//
// For a parameter, "now" is its effect's EffectBase::currentTime(), which the
// parameter reaches through the ParamSet that holds it. A parameter that isn't
// in any set follows the default timeline.
class Param {
 public:
  enum class Kind { Double, Int, String, Bytes, None };
  // How the value between two keys is found.
  enum class Interpolation { Linear, Step };

  // With a parent, this is an instance of that descriptor parameter.
  Param(std::string name, std::string type, const PropertySet* parent);

  const std::string& name() const { return name_; }
  const std::string& type() const { return type_; }
  Kind kind() const { return kind_; }
  int arity() const { return arity_; }
  Interpolation interpolation() const { return interpolation_; }
  // Whether keys may be set on this parameter (kOfxParamPropAnimates). The
  // default depends on the type, as in the parameter reference, and a plugin
  // may change it while describing the parameter.
  bool animates() const { return props_.getInt(kOfxParamPropAnimates, 0, 0) != 0; }
  PropertySet& props() { return props_; }
  const PropertySet& props() const { return props_; }

  OfxParamHandle handle() const {
    return reinterpret_cast<OfxParamHandle>(const_cast<Param*>(this));
  }
  static Param* from(OfxParamHandle h) { return reinterpret_cast<Param*>(h); }

  // --- Value ---------------------------------------------------------------

  // The value at a time. This is the static value while there are no keys.
  // Otherwise it is interpolated from the keys, and held constant outside the
  // range the keys cover.
  ParamValue value(OfxTime time) const;
  // The current value. For a keyed parameter, this is the value at its
  // effect's current time.
  ParamValue value() const { return value(currentTime()); }
  // The current time of this parameter's effect. Defined after EffectBase is
  // complete.
  OfxTime currentTime() const;
  // Sets the static value or, if the parameter has keys, the value at its
  // effect's current time, as the specification requires of a host.
  void setValue(const ParamValue& v);
  // Adds or replaces the key at this time. A parameter that does not animate
  // can't have keys, so this sets its value instead.
  void setValueAtTime(OfxTime time, const ParamValue& v);
  // The slope of the curve at a time. The slope is zero where the value is
  // held, outside the keys, and when there are fewer than two keys.
  ParamValue derivative(OfxTime time) const;
  // The area under the curve between two times. The result is exact, because
  // it uses trapezoids for the interpolated pieces and rectangles for the held
  // pieces.
  ParamValue integral(OfxTime from, OfxTime to) const;

  // Stores the string or bytes of a value, so that the C API can give the
  // plugin a pointer to them. Under a strict StringLifetime, the result is a
  // copy that expires as the lifetime requires. Otherwise the string lasts
  // until the same thread asks for this parameter's string again, at any time,
  // which meets the SameValue rule. Each thread keeps its own copy per
  // parameter, so render threads that read a string parameter at the same time
  // don't overwrite each other's copies. The copies are freed when the thread
  // ends, including those of destroyed parameters, so a long-lived thread holds
  // one string for each parameter it has read.
  const char* holdString(const ParamValue& v) const {
    if (Strings::strict()) {
      Strings::beginStringCall();
      return Strings::handOut(v.str, {this, {}, 0});
    }
    thread_local std::map<const Param*, std::string> held;
    std::string& s = held[this];
    s = v.str;
    return s.c_str();
  }

  // --- Keys ----------------------------------------------------------------

  unsigned numKeys() const { return static_cast<unsigned>(keys_.size()); }
  // The time of the nth key in time order; false if there is no such key.
  bool keyTime(unsigned index, OfxTime& time) const;
  // The index of the key at (direction 0), after (> 0) or before (< 0) a time,
  // as the parameter suite searches. Returns false if there is no such key.
  bool keyIndex(OfxTime time, int direction, int& index) const;
  bool deleteKey(OfxTime time);
  void deleteAllKeys();
  // Copies another parameter's value and keys, shifting the keys by offset. If
  // range is given and not empty, only the keys in range are copied.
  void copyFrom(const Param& other, OfxTime offset, const OfxRangeD* range);

  void initFromDefault();

 private:
  friend class ParamSet;  // ParamSet sets set_ when it takes the parameter

  struct Key {
    OfxTime time;
    ParamValue value;
  };

  // The suite searches for a key "at the indicated time (some small delta)".
  static constexpr double kSameTime = 1e-6;

  void putKey(OfxTime time, const ParamValue& v);
  void keysChanged() { props_.set(kOfxParamPropIsAnimating, 0, keys_.empty() ? 0 : 1); }

  std::string name_, type_;
  Kind kind_ = Kind::None;
  Interpolation interpolation_ = Interpolation::Step;
  int arity_ = 0;
  PropertySet props_;
  ParamValue value_;               // the value while there are no keys
  std::vector<Key> keys_;          // in increasing time order
  const ParamSet* set_ = nullptr;  // the set holding it, if any
};

namespace detail {

// For each parameter type: its value kind, how many values it has, and how it
// animates. The generated param_type_prop_sets gives each type's property set.
//
// The animation column follows the "Animation" entries of the parameter
// reference. The numeric types animate by default. The group, page and push
// button types cannot animate at all. The string, custom, boolean, choice and
// string-choice types animate only on a host that says it supports animating
// them. For those types the column's default is off, as on a host without that
// support, so they animate only if the plugin asks. None of those types
// interpolate: a value between two keys is the value at the earlier key.
struct ParamKindInfo {
  const char* type;
  Param::Kind kind;
  int arity;
  Param::Interpolation interpolation;
  bool animates;
};

inline constexpr Param::Interpolation kLinear = Param::Interpolation::Linear;
inline constexpr Param::Interpolation kStep = Param::Interpolation::Step;

inline constexpr ParamKindInfo kParamKinds[] = {
    {kOfxParamTypeInteger, Param::Kind::Int, 1, kLinear, true},
    {kOfxParamTypeInteger2D, Param::Kind::Int, 2, kLinear, true},
    {kOfxParamTypeInteger3D, Param::Kind::Int, 3, kLinear, true},
    {kOfxParamTypeBoolean, Param::Kind::Int, 1, kStep, false},
    {kOfxParamTypeChoice, Param::Kind::Int, 1, kStep, false},
    {kOfxParamTypeStrChoice, Param::Kind::String, 1, kStep, false},
    {kOfxParamTypeDouble, Param::Kind::Double, 1, kLinear, true},
    {kOfxParamTypeDouble2D, Param::Kind::Double, 2, kLinear, true},
    {kOfxParamTypeDouble3D, Param::Kind::Double, 3, kLinear, true},
    {kOfxParamTypeRGB, Param::Kind::Double, 3, kLinear, true},
    {kOfxParamTypeRGBA, Param::Kind::Double, 4, kLinear, true},
    {kOfxParamTypeString, Param::Kind::String, 1, kStep, false},
    {kOfxParamTypeCustom, Param::Kind::String, 1, kStep, false},
    {kOfxParamTypeBytes, Param::Kind::Bytes, 1, kStep, false},
    {kOfxParamTypeGroup, Param::Kind::None, 0, kStep, false},
    {kOfxParamTypePage, Param::Kind::None, 0, kStep, false},
    {kOfxParamTypePushButton, Param::Kind::None, 0, kStep, false},
    {kOfxParamTypeParametric, Param::Kind::None, 0, kStep, false},
};

inline const ParamKindInfo* paramKind(std::string_view type) {
  for (const auto& k : kParamKinds)
    if (type == k.type)
      return &k;
  return nullptr;
}

// The nearest int to v, held to the range of int. The arithmetic on an integer
// parameter is done in double, because a difference, a sum, a rate of change or
// an area of two ints may not fit in an int.
inline int roundToInt(double v) {
  return static_cast<int>(std::clamp(std::round(v), double(INT_MIN), double(INT_MAX)));
}

// The value a fraction f of the way from a to b. Integers interpolate and
// round. A string can't be interpolated, so the result keeps a's string.
inline ParamValue mix(const ParamValue& a, const ParamValue& b, double f) {
  ParamValue out = a;
  for (size_t i = 0; i < out.doubles.size() && i < b.doubles.size(); ++i)
    out.doubles[i] = a.doubles[i] + (b.doubles[i] - a.doubles[i]) * f;
  for (size_t i = 0; i < out.ints.size() && i < b.ints.size(); ++i)
    out.ints[i] = roundToInt(a.ints[i] + (double(b.ints[i]) - a.ints[i]) * f);
  return out;
}

// A value with as many numbers as v, all zero: the starting point for a rate of
// change or an area.
inline ParamValue zeros(const ParamValue& v) {
  ParamValue out;
  out.doubles.assign(v.doubles.size(), 0.0);
  out.ints.assign(v.ints.size(), 0);
  return out;
}

}  // namespace detail

inline ParamValue Param::value(OfxTime time) const {
  if (keys_.empty())
    return value_;
  if (time <= keys_.front().time)
    return keys_.front().value;
  if (time >= keys_.back().time)
    return keys_.back().value;
  auto next = std::upper_bound(keys_.begin(), keys_.end(), time,
                               [](OfxTime t, const Key& k) { return t < k.time; });
  const Key& before = *(next - 1);
  if (interpolation_ == Interpolation::Step)
    return before.value;
  return detail::mix(before.value, next->value,
                     (time - before.time) / (next->time - before.time));
}

inline void Param::putKey(OfxTime time, const ParamValue& v) {
  auto at = std::lower_bound(keys_.begin(), keys_.end(), time,
                             [](const Key& k, OfxTime t) { return k.time < t; });
  if (at != keys_.end() && std::fabs(at->time - time) <= kSameTime)
    at->value = v;
  else
    keys_.insert(at, Key{time, v});
  keysChanged();
}

inline void Param::setValue(const ParamValue& v) {
  if (keys_.empty())
    value_ = v;
  else  // a keyed parameter has no value apart from its curve
    putKey(currentTime(), v);
}

inline void Param::setValueAtTime(OfxTime time, const ParamValue& v) {
  if (!animates()) {
    Logger::debug("{} does not animate: setting its value, not a key at {}", name_, time);
    setValue(v);
    return;
  }
  putKey(time, v);
}

inline ParamValue Param::derivative(OfxTime time) const {
  ParamValue out = detail::zeros(value(time));
  if (interpolation_ == Interpolation::Step || keys_.size() < 2 ||
      time < keys_.front().time || time >= keys_.back().time)
    return out;
  auto next = std::upper_bound(keys_.begin(), keys_.end(), time,
                               [](OfxTime t, const Key& k) { return t < k.time; });
  const Key& before = *(next - 1);
  const double dt = next->time - before.time;
  for (size_t i = 0; i < out.doubles.size() && i < next->value.doubles.size(); ++i)
    out.doubles[i] = (next->value.doubles[i] - before.value.doubles[i]) / dt;
  for (size_t i = 0; i < out.ints.size() && i < next->value.ints.size(); ++i)
    out.ints[i] =
        detail::roundToInt((double(next->value.ints[i]) - before.value.ints[i]) / dt);
  return out;
}

inline ParamValue Param::integral(OfxTime from, OfxTime to) const {
  const double sign = to < from ? -1.0 : 1.0;
  if (to < from)
    std::swap(from, to);
  ParamValue total = detail::zeros(value(from));
  std::vector<double> intArea(total.ints.size(), 0.0);
  // Between two keys the curve is a straight line or a constant, so cutting
  // the range at every key inside it makes each piece exact.
  std::vector<OfxTime> cuts{from};
  for (const Key& k : keys_)
    if (k.time > from && k.time < to)
      cuts.push_back(k.time);
  cuts.push_back(to);
  for (size_t piece = 0; piece + 1 < cuts.size(); ++piece) {
    const double dt = cuts[piece + 1] - cuts[piece];
    const ParamValue a = value(cuts[piece]);
    const ParamValue b =
        interpolation_ == Interpolation::Step ? a : value(cuts[piece + 1]);
    for (size_t i = 0; i < total.doubles.size() && i < b.doubles.size(); ++i)
      total.doubles[i] += (a.doubles[i] + b.doubles[i]) * 0.5 * dt;
    for (size_t i = 0; i < intArea.size() && i < b.ints.size(); ++i)
      intArea[i] += (double(a.ints[i]) + b.ints[i]) * 0.5 * dt;
  }
  for (double& d : total.doubles) d *= sign;
  for (size_t i = 0; i < intArea.size(); ++i)
    total.ints[i] = detail::roundToInt(sign * intArea[i]);
  return total;
}

inline bool Param::keyTime(unsigned index, OfxTime& time) const {
  if (index >= keys_.size())
    return false;
  time = keys_[index].time;
  return true;
}

inline bool Param::keyIndex(OfxTime time, int direction, int& index) const {
  index = -1;
  for (size_t i = 0; i < keys_.size(); ++i) {
    const OfxTime t = keys_[i].time;
    if (direction == 0 && std::fabs(t - time) <= kSameTime)
      index = static_cast<int>(i);
    else if (direction > 0 && t > time + kSameTime)
      index = static_cast<int>(i);  // the first key after the time
    else if (direction < 0 && t < time - kSameTime)
      index = static_cast<int>(i);  // the last key before the time: keep looking
    if (index >= 0 && direction >= 0)
      break;
  }
  return index >= 0;
}

inline bool Param::deleteKey(OfxTime time) {
  int index = -1;
  if (!keyIndex(time, 0, index))
    return false;
  keys_.erase(keys_.begin() + index);
  keysChanged();
  return true;
}

inline void Param::deleteAllKeys() {
  keys_.clear();
  keysChanged();
}

inline void Param::copyFrom(const Param& other, OfxTime offset, const OfxRangeD* range) {
  // "To choose all animation in paramFrom set frameRange to [0, 0]".
  const bool whole = !range || (range->min == 0 && range->max == 0);
  std::vector<Key> copied;  // built first, so copying a parameter onto itself
  if (animates())           // shifts its keys rather than losing them
    for (const Key& k : other.keys_)
      if (whole || (k.time >= range->min && k.time <= range->max))
        copied.push_back(Key{k.time + offset, k.value});
  value_ = other.value_;
  keys_ = std::move(copied);
  keysChanged();
}

inline void Param::initFromDefault() {
  keys_.clear();
  keysChanged();
  value_ = ParamValue();
  switch (kind_) {
    case Kind::Double:
      value_.doubles.assign(arity_, 0.0);
      for (int i = 0; i < arity_; ++i)
        value_.doubles[i] = props_.getDouble(kOfxParamPropDefault, i);
      break;
    case Kind::Int:
      value_.ints.assign(arity_, 0);
      for (int i = 0; i < arity_; ++i)
        value_.ints[i] = props_.getInt(kOfxParamPropDefault, i);
      break;
    case Kind::String:
      value_.str = props_.getString(kOfxParamPropDefault);
      break;
    case Kind::Bytes:
      // A pointer to an OfxBytes that the plugin keeps, or no default.
      if (const auto* d = props_.find(kOfxParamPropDefault);
          d && d->type == PropertySet::Type::Pointer) {
        void* p = nullptr;
        props_.get(kOfxParamPropDefault, 0, &p);
        if (const auto* bytes = static_cast<const OfxBytes*>(p); bytes && bytes->data)
          value_.str.assign(reinterpret_cast<const char*>(bytes->data), bytes->length);
      }
      break;
    case Kind::None:
      break;
  }
}

inline Param::Param(std::string name, std::string type, const PropertySet* parent)
    : name_(std::move(name)), type_(std::move(type)) {
  const detail::ParamKindInfo* info = detail::paramKind(type_);
  if (!info)
    throw std::runtime_error("unknown parameter type " + type_);
  kind_ = info->kind;
  arity_ = info->arity;
  interpolation_ = info->interpolation;
  props_ = PropertySet(param_type_prop_sets.at(type_), parent);
  if (parent) {  // instance: the host-written animation state
    props_.set(kOfxParamPropIsAnimating, 0, 0);
    props_.set(kOfxParamPropIsAutoKeying, 0, 0);
    return;
  }
  // Descriptor: set the defaults that the metadata can't express, because they
  // are derived from the parameter's name or value type. The other defaults
  // come from the metadata.
  props_.set(kOfxPropType, 0, kOfxTypeParameter);
  props_.set(kOfxPropName, 0, name_.c_str());
  props_.set(kOfxPropLabel, 0, name_.c_str());
  props_.set(kOfxPropShortLabel, 0, name_.c_str());
  props_.set(kOfxPropLongLabel, 0, name_.c_str());
  props_.set(kOfxParamPropType, 0, type_.c_str());
  props_.set(kOfxParamPropScriptName, 0, name_.c_str());
  props_.set(kOfxParamPropAnimates, 0, info->animates ? 1 : 0);
  bool colour = type_ == kOfxParamTypeRGB || type_ == kOfxParamTypeRGBA;
  for (int i = 0; i < arity_; ++i) {
    if (kind_ == Kind::Double) {
      props_.set(kOfxParamPropDefault, i, 0.0);
      props_.set(kOfxParamPropMin, i, -DBL_MAX);
      props_.set(kOfxParamPropMax, i, DBL_MAX);
      props_.set(kOfxParamPropDisplayMin, i, colour ? 0.0 : -DBL_MAX);
      props_.set(kOfxParamPropDisplayMax, i, colour ? 1.0 : DBL_MAX);
    } else if (kind_ == Kind::Int) {
      props_.set(kOfxParamPropDefault, i, 0);
      props_.set(kOfxParamPropMin, i, INT_MIN);
      props_.set(kOfxParamPropMax, i, INT_MAX);
      props_.set(kOfxParamPropDisplayMin, i, INT_MIN);
      props_.set(kOfxParamPropDisplayMax, i, INT_MAX);
    } else if (kind_ == Kind::String) {
      props_.set(kOfxParamPropDefault, i, "");
    }
  }
}

// The parameters of one effect, in definition order.
class ParamSet {
 public:
  explicit ParamSet(EffectBase* owner) : owner_(owner) {}

  // The parameters point back at this set, and a plugin holds the set's handle.
  ParamSet(const ParamSet&) = delete;
  ParamSet& operator=(const ParamSet&) = delete;

  // The effect's property set, which the specification also uses as the
  // parameter set's property set.
  PropertySet& props();
  std::vector<std::unique_ptr<Param>>& params() { return params_; }
  const std::vector<std::unique_ptr<Param>>& params() const { return params_; }
  EffectBase* owner() { return owner_; }
  const EffectBase* owner() const { return owner_; }

  // Takes ownership of a parameter, which from then on reads the time from this
  // set's effect. A parameter pushed straight onto params() follows the default
  // timeline.
  Param* add(std::unique_ptr<Param> param) {
    param->set_ = this;
    params_.push_back(std::move(param));
    return params_.back().get();
  }

  Param* find(std::string_view name) {
    for (auto& p : params_)
      if (p->name() == name)
        return p.get();
    return nullptr;
  }

  OfxParamSetHandle handle() const {
    return reinterpret_cast<OfxParamSetHandle>(const_cast<ParamSet*>(this));
  }
  static ParamSet* from(OfxParamSetHandle h) { return reinterpret_cast<ParamSet*>(h); }

 private:
  std::vector<std::unique_ptr<Param>> params_;
  EffectBase* owner_;
};

// ---------------------------------------------------------------------------
// Clips and images
// ---------------------------------------------------------------------------

// One clip of an effect descriptor or of an instance. A host derives from this
// to attach its own pixel storage to an instance's clips; see
// EffectInstance::makeClip.
class Clip {
 public:
  // propSet is "ClipDescriptor" or "ClipInstance". The property set of an
  // instance clip has its descriptor clip's property set as its parent.
  Clip(std::string name, std::string_view propSet, const PropertySet* parent)
      : name_(std::move(name)), props_(propSet, parent) {}
  virtual ~Clip() = default;

  Clip(const Clip&) = delete;
  Clip& operator=(const Clip&) = delete;

  const std::string& name() const { return name_; }
  bool isOutput() const { return name_ == kOfxImageEffectOutputClipName; }
  PropertySet& props() { return props_; }
  const PropertySet& props() const { return props_; }

  // As negotiated on a clip instance.
  PixelComponents components() const {
    return pixelComponentsFromName(props_.getString(kOfxImageEffectPropComponents))
        .value_or(PixelComponents::RGBA);
  }
  PixelDepth depth() const {
    return pixelDepthFromName(props_.getString(kOfxImageEffectPropPixelDepth))
        .value_or(PixelDepth::Float);
  }

  OfxImageClipHandle handle() const {
    return reinterpret_cast<OfxImageClipHandle>(const_cast<Clip*>(this));
  }
  static Clip* from(OfxImageClipHandle h) { return reinterpret_cast<Clip*>(h); }

  // The instance this clip belongs to, or null on a descriptor clip.
  EffectInstance* owner = nullptr;

 private:
  std::string name_;
  PropertySet props_;
};

// An image handle. The "Image" property set *is* the image, so the image is
// recovered from the plugin's handle with a downcast instead of a side table.
// A host derives from this class to attach the pixels.
class Image : public PropertySet {
 public:
  Image() : PropertySet("Image") {}
  // PropertySet has no virtual destructor, so this class adds one. from() uses
  // a static_cast, which adjusts the pointer for that difference and keeps the
  // handle round trip exact.
  virtual ~Image() = default;

  Image(const Image&) = delete;
  Image& operator=(const Image&) = delete;

  static Image* from(OfxPropertySetHandle h) {
    return static_cast<Image*>(PropertySet::from(h));
  }

  // The clip this image was fetched from.
  Clip* clip = nullptr;
};

// ---------------------------------------------------------------------------
// Effects
// ---------------------------------------------------------------------------

// What an OfxImageEffectHandle points to: a descriptor or an instance.
class EffectBase {
 public:
  explicit EffectBase(Plugin& plugin) : plugin_(plugin), params_(this) {}
  virtual ~EffectBase() = default;

  EffectBase(const EffectBase&) = delete;
  EffectBase& operator=(const EffectBase&) = delete;

  virtual bool isInstance() const = 0;

  Plugin& plugin() const { return plugin_; }
  PropertySet& props() { return props_; }
  const PropertySet& props() const { return props_; }
  ParamSet& params() { return params_; }
  const ParamSet& params() const { return params_; }
  std::vector<std::unique_ptr<Clip>>& clips() { return clips_; }
  const std::vector<std::unique_ptr<Clip>>& clips() const { return clips_; }

  Clip* clip(std::string_view name) {
    for (auto& c : clips_)
      if (c->name() == name)
        return c.get();
    return nullptr;
  }

  // The time at which the parameter suite reads and sets a parameter's value
  // when the plugin gives no time (paramGetValue, paramSetValue). By default
  // this is the default timeline's current time. A host that keeps time per
  // viewer or per instance, behind its own timeline suite, returns that time
  // here.
  virtual OfxTime currentTime() const { return timeline().current; }

  // The parameter set that the image effect suite's getParamSet gives the
  // plugin: by default, this effect's ParamSet. A host with its own parameter
  // system returns its own handle, and registers a parameter suite that
  // understands that handle. See paramSuite() for what else that involves.
  virtual OfxParamSetHandle paramSetHandle() const { return params_.handle(); }

  OfxImageEffectHandle handle() const {
    return reinterpret_cast<OfxImageEffectHandle>(const_cast<EffectBase*>(this));
  }
  static EffectBase* from(OfxImageEffectHandle h) {
    return reinterpret_cast<EffectBase*>(h);
  }

 protected:
  Plugin& plugin_;
  PropertySet props_;
  ParamSet params_;
  std::vector<std::unique_ptr<Clip>> clips_;
};

inline PropertySet& ParamSet::props() { return owner_->props(); }

inline OfxTime Param::currentTime() const {
  const EffectBase* effect = set_ ? set_->owner() : nullptr;
  return effect ? effect->currentTime() : timeline().current.load();
}

// The result of Describe (no context) or of DescribeInContext, which is where
// the plugin defines its clips and parameters.
class EffectDescriptor : public EffectBase {
 public:
  EffectDescriptor(Plugin& plugin, const EffectDescriptor* global, std::string context)
      : EffectBase(plugin), context_(std::move(context)) {
    props_ = PropertySet("EffectDescriptor", global ? &global->props() : nullptr);
    if (global)
      return;
    // The descriptor properties that the host writes. The spec defaults come
    // from the metadata.
    props_.set(kOfxPropType, 0, kOfxTypeImageEffect);
    props_.set(kOfxPluginPropFilePath, 0, plugin.bundlePath().string().c_str());
  }

  bool isInstance() const override { return false; }

  const std::string& context() const { return context_; }

  std::vector<std::string> supportedContexts() const {
    return props_.getStrings(kOfxImageEffectPropSupportedContexts);
  }

  std::vector<PixelDepth> supportedDepths() const {
    std::vector<PixelDepth> out;
    for (const auto& name : props_.getStrings(kOfxImageEffectPropSupportedPixelDepths))
      if (auto d = pixelDepthFromName(name))
        out.push_back(*d);
    return out;
  }

  Clip* defineClip(const std::string& name) {
    auto clip = std::make_unique<Clip>(name, "ClipDescriptor", nullptr);
    PropertySet& p = clip->props();
    // The defaults derived from the name. The rest come from the metadata.
    p.set(kOfxPropType, 0, kOfxTypeClip);
    p.set(kOfxPropName, 0, name.c_str());
    p.set(kOfxPropLabel, 0, name.c_str());
    p.set(kOfxPropShortLabel, 0, name.c_str());
    p.set(kOfxPropLongLabel, 0, name.c_str());
    clips_.push_back(std::move(clip));
    return clips_.back().get();
  }

  Param* defineParam(const std::string& type, const std::string& name) {
    return params_.add(std::make_unique<Param>(name, type, nullptr));
  }

 private:
  std::string context_;
};

// The project that an instance belongs to, as the specification has the host
// write it onto the instance's property set. A host keeps its own, richer
// model of a project, and fills this in for each instance it creates.
struct InstanceProject {
  OfxPointD size{64, 64};    // the project window, in canonical pixels
  OfxPointD offset{0, 0};    // the window's bottom-left corner
  OfxPointD extent{64, 64};  // the project size measured from the origin
  double pixelAspectRatio = 1.0;
  double frameRate = 25.0;
  double duration = 1.0;
  bool sequentialRender = false;
  bool interactive = false;
};

// The per-clip values a host decides when it instantiates an effect: the pixel
// format it negotiates for the clip and the clip's temporal properties.
// Everything else on a clip instance follows from these or from the descriptor.
struct ClipProperties {
  PixelComponents components = PixelComponents::RGBA;
  PixelDepth depth = PixelDepth::Float;
  double pixelAspectRatio = 1.0;
  double frameRate = 25.0;
  OfxRangeD frameRange{0, 0};
  const char* fieldOrder = kOfxImageFieldNone;
  bool continuousSamples = false;
};

// One clip's part of a plugin's reply to GetClipPreferences: the format the
// plugin wants for the clip and, for an input, the colourspaces the plugin
// would like for the clip (OFX 1.5), best first.
struct ClipPreference {
  PixelComponents components = PixelComponents::RGBA;
  PixelDepth depth = PixelDepth::Float;
  double pixelAspectRatio = 1.0;
  std::vector<std::string> preferredColourspaces;
};

// A plugin's reply to GetClipPreferences, as returned and before any of it is
// applied. Where the plugin set nothing, the value is the one the host offered.
struct ClipPreferences {
  std::map<std::string, ClipPreference> clips;  // by clip name
  // The output clip's premultiplication, if the plugin changed the offered
  // value. Without it, each clip's premultiplication follows from its
  // components.
  std::optional<std::string> premultiplication;
  // The output clip's timing, and whether the effect varies from frame to
  // frame even when nothing the effect depends on changes
  // (kOfxImageEffectFrameVarying).
  double frameRate = 25.0;
  std::string fieldOrder = kOfxImageFieldNone;
  bool continuousSamples = false;
  bool frameVarying = false;
  // Everything the plugin wrote, for anything the fields above don't cover.
  PropertySet outArgs;
};

// A plugin's reply to IsIdentity. kOfxStatOK with a clip means the output is
// that clip's image at `time`, and Render should not be called. The plugin may
// have shifted `time` from the time the host asked about. kOfxStatReplyDefault
// means the host should render. Any other status is an error the plugin
// reported, and the host must not render in that case either.
struct Identity {
  OfxStatus status = kOfxStatReplyDefault;
  std::string clip;  // empty unless the plugin returned a clip
  OfxTime time = 0;

  bool isIdentity() const { return status == kOfxStatOK && !clip.empty(); }
};

// What a host asks a plugin to render. The defaults describe a single frame at
// full scale with no fields. The sequence calls also use frameRange and
// frameStep.
struct RenderArgs {
  OfxTime time = 0;
  OfxRectI renderWindow{0, 0, 0, 0};
  OfxPointD renderScale{1.0, 1.0};
  const char* field = kOfxImageFieldNone;
  bool sequentialRender = false;
  bool interactiveRender = false;
  bool draft = false;
  bool openGL = false;
  // Metal render (OFX 1.5): images are id<MTLBuffer>s, and the plugin
  // enqueues its work on this id<MTLCommandQueue>.
  bool metal = false;
  void* metalCommandQueue = nullptr;
  // CUDA render (OFX 1.5): images are device pointers, and the plugin
  // enqueues its work on this CUstream (a cudaStream_t), if there is one.
  bool cuda = false;
  void* cudaStream = nullptr;
  OfxRangeD frameRange{0, 0};
  double frameStep = 1.0;
};

// A live effect: the object that the plugin's actions run on.
//
// Construction and destruction follow a contract, because the hooks below are
// virtual, and so are unavailable while a base class constructor or destructor
// runs. A derived class calls createClips() at the end of its own constructor,
// and destroyInstance() at the start of its own destructor. The base destructor
// still destroys an instance that was created, for a host that has nothing to
// tear down.
class EffectInstance : public EffectBase {
 public:
  EffectInstance(const EffectDescriptor& contextDescriptor,
                 const InstanceProject& project);
  ~EffectInstance() override { destroyInstance(); }

  bool isInstance() const override { return true; }

  const EffectDescriptor& descriptor() const { return desc_; }
  const InstanceProject& project() const { return project_; }

  // --- The actions ---------------------------------------------------------
  //
  // How each driver below handles the status that the plugin returns:
  //
  // - A driver that returns a result (regionOfDefinition(),
  //   getRegionsOfInterest(), getFramesNeeded(), getTimeDomain(),
  //   getOutputColourspace(), queryClipPreferences()) returns what the plugin
  //   wrote on kOfxStatOK, and the specification's default on
  //   kOfxStatReplyDefault. Where the specification gives a default (the
  //   region of definition, each clip's region of interest and frames needed,
  //   each clip preference), the driver first writes the default into the
  //   out-args, so a value that the plugin leaves alone comes back as that
  //   default. Returning kOfxStatOK without writing to the out-args breaks the
  //   specification, which says the plugin should return kOfxStatReplyDefault
  //   in that case. The driver warns and treats the status as
  //   kOfxStatReplyDefault. getOutputColourspace() treats an empty result as no
  //   colourspace. Any other status is an error the plugin reported, not a
  //   request for the default, and the driver throws openfx::OfxException with
  //   that status as its code().
  // - isIdentity() returns the status in its Identity, since for IsIdentity
  //   the status is itself the result.
  // - create() throws openfx::OfxException unless the plugin succeeds, as
  //   Plugin::load() and describe() do, since nothing can follow a failure.
  // - Every other driver returns the status for the host to act on.

  // kOfxActionCreateInstance.
  void create() {
    requireSuccess(action(kOfxActionCreateInstance, nullptr, nullptr),
                   plugin_.id() + ": create instance failed");
  }

  // Sends any action to this instance. Every driver below sends its action
  // through this function, between beforeAction() and afterAction(). A
  // successful CreateInstance or DestroyInstance is recorded however it was
  // sent, so the destructor destroys the instance only if the plugin still has
  // it. plugin().call() goes straight to the plugin's main entry point and
  // bypasses all of this.
  OfxStatus action(const char* name, PropertySet* inArgs, PropertySet* outArgs);

  // Sends BeginInstanceChanged, InstanceChanged and EndInstanceChanged for one
  // parameter change, which is what a plugin that caches state expects. All
  // three actions are sent whatever each one returns. The status is the first
  // of the three that is not a success, or else InstanceChanged's status.
  OfxStatus paramChanged(Param& param, const char* reason, OfxTime time,
                         OfxPointD renderScale);

  // kOfxImageEffectActionGetClipPreferences, in two steps that a host may call
  // separately. queryClipPreferences() offers defaultClipPreferences() and
  // returns the plugin's reply without applying any of it. If the plugin
  // replied with the default, it returns nothing, and the defaults stand. Only
  // the output clip and the attached inputs have per-clip properties for the
  // plugin to reply in. applyClipPreferences() writes a reply onto the clip
  // instances and returns whether anything changed. Between the two steps, a
  // host may refuse anything it can't do, such as a depth or a frame rate it
  // doesn't support, by changing the reply. getClipPreferences() does both
  // steps.
  //
  // The specification has a host ask for clip preferences whenever a clip is
  // attached, but never before every non-optional clip is attached.
  ClipPreferences defaultClipPreferences() const;
  std::optional<ClipPreferences> queryClipPreferences();
  bool applyClipPreferences(const ClipPreferences& preferences);
  bool getClipPreferences() {
    return applyClipPreferences(
        queryClipPreferences().value_or(defaultClipPreferences()));
  }

  // kOfxImageEffectFrameVarying, as set by the last clip preferences applied.
  // If true, the effect produces a different image at every frame even if
  // nothing changes.
  bool frameVarying() const { return frameVarying_; }

  // What the plugin asked for in Describe (kOfxImageEffectInstancePropSequentialRender):
  // 0 if it doesn't care, 1 if it must be rendered in frame order to be
  // correct, or 2 if it prefers to be. The host writes its own value onto the
  // instance, so the plugin's request is read from the descriptor.
  int sequentialRenderRequest() const {
    return desc_.props().getInt(kOfxImageEffectInstancePropSequentialRender, 0, 0);
  }

  // The effect's region of definition: what the plugin returns, or else the
  // union of its connected inputs, or else the project. The region is in
  // canonical coordinates, but the plugin is told the render scale of the
  // request.
  OfxRectD regionOfDefinition(OfxTime time, OfxPointD renderScale = {1.0, 1.0});

  // Whether a GetRegionOfDefinition action for this instance is in progress on
  // this thread, however it was sent, meaning the plugin is still working out
  // its region. A GetRegionOfDefinition on another thread, such as a render
  // asking for the output's region at the same time, is not recursion on this
  // thread.
  bool regionOfDefinitionInFlight() const {
    const auto& inFlight = regionsInFlight();
    return std::find(inFlight.begin(), inFlight.end(), this) != inFlight.end();
  }

  // kOfxImageEffectActionIsIdentity: whether the output is a copy of one of
  // the inputs, and of which frame.
  Identity isIdentity(OfxTime time, const OfxRectI& window, OfxPointD renderScale,
                      const char* field);

  // kOfxImageEffectActionGetRegionsOfInterest: the region the plugin needs from
  // each input clip to render the requested region. A clip that the plugin
  // doesn't set keeps the requested region, which is the specification's
  // default.
  std::map<std::string, OfxRectD> getRegionsOfInterest(OfxTime time,
                                                       const OfxRectD& regionOfInterest,
                                                       OfxPointD renderScale);

  // kOfxImageEffectActionGetFramesNeeded: the frame ranges the plugin needs
  // from each input clip, defaulting to the single frame being rendered.
  std::map<std::string, std::vector<OfxRangeD>> getFramesNeeded(OfxTime time);

  // kOfxImageEffectActionGetTimeDomain: the frame range over which the plugin
  // can produce images, if the plugin returns one. The specification lets a
  // host call it only on an instance in the general context.
  std::optional<OfxRangeD> getTimeDomain();

  // kOfxImageEffectActionGetOutputColourspace: the colourspace that the plugin
  // will write its output in, given the colourspaces the host prefers. The
  // result may be a cross-reference to an input clip (see
  // clipColourspaceRefTarget).
  std::optional<std::string> getOutputColourspace(
      const std::vector<std::string>& preferred);

  // The actions that carry no arguments at all.
  OfxStatus purgeCaches() { return action(kOfxActionPurgeCaches, nullptr, nullptr); }
  OfxStatus syncPrivateData() {
    return action(kOfxActionSyncPrivateData, nullptr, nullptr);
  }
  OfxStatus beginInstanceEdit() {
    return action(kOfxActionBeginInstanceEdit, nullptr, nullptr);
  }
  OfxStatus endInstanceEdit() {
    return action(kOfxActionEndInstanceEdit, nullptr, nullptr);
  }

  OfxStatus beginSequenceRender(const RenderArgs& args);
  OfxStatus render(const RenderArgs& args);
  OfxStatus endSequenceRender(const RenderArgs& args);

  // --- Hooks the image effect suite calls on the host ----------------------
  //
  // Each of these may throw. The suite entry point that called the hook catches
  // the exception and returns a status to the plugin instead: the code of an
  // openfx::OfxException, kOfxStatErrMemory for std::bad_alloc, or
  // kOfxStatFailed for anything else. If abort() throws, the plugin gets 0.

  // An image of this clip at this time, covering region if the plugin asked
  // for a region. Null means the clip has no image to give (kOfxStatFailed).
  virtual Image* fetchImage(Clip& clip, OfxTime time, const OfxRectD* region) = 0;
  virtual void releaseImage(Image& image) = 0;
  // One clip's region of definition, or false if the clip has none
  // (kOfxStatFailed). By default an input clip has none, and the output clip
  // has the effect's region, which this function gets from the plugin with
  // regionOfDefinition(). That call re-enters the plugin from inside the
  // plugin's own suite call. So while a GetRegionOfDefinition for this instance
  // is in progress, the plugin is asking for the region that it is working out
  // itself, and the default returns false instead of asking again and
  // recursing. A host that keeps the last region, or knows the regions of its
  // inputs, overrides this.
  virtual bool clipRegionOfDefinition(Clip& clip, OfxTime time, OfxRectD& out) {
    if (!clip.isOutput() || regionOfDefinitionInFlight())
      return false;
    out = regionOfDefinition(time);
    return true;
  }
  // Whether the host wants the render in progress abandoned.
  virtual bool abort() { return false; }

 protected:
  // Creates the clip instances. Call this from the derived constructor, because
  // makeClip() and clipProperties() are virtual, and reach the derived class
  // only after the derived class's members exist.
  void createClips();

  // Sends kOfxActionDestroyInstance, once, if the plugin created the instance
  // and no DestroyInstance has succeeded since. Call this from the derived
  // destructor if the plugin may still use the host during DestroyInstance.
  // Destructors run this function, so any exception from the action is logged
  // and stops here.
  void destroyInstance() noexcept {
    if (!created_)
      return;
    created_ = false;
    try {
      action(kOfxActionDestroyInstance, nullptr, nullptr);
    } catch (...) {
      logCurrentException("{}: destroy instance", plugin_.ofxPlugin()->pluginIdentifier);
    }
  }

  // Makes one clip instance of this descriptor clip. The default is a plain
  // Clip. A host that attaches storage to its clips returns its own subclass,
  // constructed with
  // Clip(descriptorClip.name(), "ClipInstance", &descriptorClip.props()).
  virtual std::unique_ptr<Clip> makeClip(const Clip& descriptorClip) {
    return std::make_unique<Clip>(descriptorClip.name(), "ClipInstance",
                                  &descriptorClip.props());
  }

  // The format and timing this host negotiates for one clip.
  virtual ClipProperties clipProperties(const Clip& descriptorClip) const = 0;

  // --- Hooks around every action ------------------------------------------
  //
  // A driver fills in the arguments it knows about and discards the rest.
  // These hooks see every action that action() sends, with the argument sets
  // the driver built, or null where the action has none. beforeAction() may add
  // or change a property, such as a property of the host's own, or a property
  // from a newer specification than the driver's (for example
  // kOfxImageEffectPropCudaStream on Render). afterAction() may read back any
  // property the plugin wrote that the driver ignores. Either hook may throw to
  // the driver's caller. If beforeAction() throws, the action is not sent. A
  // DestroyInstance sent from the base destructor reaches only these base
  // no-ops, because the derived class is gone by then.
  virtual void beforeAction(const char* /*action*/, PropertySet* /*inArgs*/,
                            PropertySet* /*outArgs*/) {}
  virtual void afterAction(const char* /*action*/, PropertySet* /*inArgs*/,
                           PropertySet* /*outArgs*/, OfxStatus /*status*/) {}

 private:
  OfxRectD defaultRegionOfDefinition(OfxTime time);

  // Sends an action whose result a driver returns. The status is kOfxStatOK or
  // kOfxStatReplyDefault, which the driver handles differently. For any other
  // status, this throws the exception described by the rule above.
  OfxStatus query(const char* name, PropertySet* inArgs, PropertySet* outArgs) {
    const std::size_t writes = outArgs ? outArgs->writes() : 0;
    const OfxStatus status = action(name, inArgs, outArgs);
    if (!actionSucceeded(status))
      throw OfxException(status, plugin_.id() + ": " + name + " failed");
    if (status == kOfxStatOK && outArgs && outArgs->writes() == writes) {
      Logger::warn(
          "{}: {} answered kOfxStatOK but set nothing in its out-args; "
          "taking it as kOfxStatReplyDefault",
          plugin_.id(), name);
      return kOfxStatReplyDefault;
    }
    return status;
  }

  // The instances with a GetRegionOfDefinition in flight on this thread,
  // innermost last.
  static std::vector<const EffectInstance*>& regionsInFlight() {
    thread_local std::vector<const EffectInstance*> inFlight;
    return inFlight;
  }
  // Keeps an instance, if given one, on this thread's list for as long as this
  // object lives.
  class InFlight {
   public:
    explicit InFlight(const EffectInstance* instance) : instance_(instance) {
      if (instance_)
        regionsInFlight().push_back(instance_);
    }
    ~InFlight() {
      if (instance_)
        regionsInFlight().pop_back();
    }
    InFlight(const InFlight&) = delete;
    InFlight& operator=(const InFlight&) = delete;

   private:
    const EffectInstance* instance_;
  };

  const EffectDescriptor& desc_;
  InstanceProject project_;
  bool created_ = false;
  bool frameVarying_ = false;
};

inline EffectInstance::EffectInstance(const EffectDescriptor& contextDescriptor,
                                      const InstanceProject& project)
    : EffectBase(contextDescriptor.plugin()), desc_(contextDescriptor),
      project_(project) {
  props_ = PropertySet("EffectInstance", &contextDescriptor.props());
  propsets::EffectInstance inst(props_.handle(), PropertySet::hostSuite());
  inst.setType(kOfxTypeImageEffectInstance)
      .setContext(contextDescriptor.context().c_str())
      .setPluginHandle(contextDescriptor.plugin().ofxPlugin())
      .setInstanceData(nullptr)
      .setProjectSize(project.size)
      .setProjectOffset(project.offset)
      .setProjectExtent(project.extent)
      .setProjectPixelAspectRatio(project.pixelAspectRatio)
      .setEffectDuration(project.duration)
      .setSequentialRender(project.sequentialRender)
      .setFrameRate(project.frameRate)
      .setIsInteractive(project.interactive);

  for (const auto& descParam : contextDescriptor.params().params()) {
    auto param = std::make_unique<Param>(descParam->name(), descParam->type(),
                                         &descParam->props());
    param->initFromDefault();
    params_.add(std::move(param));
  }
}

inline void EffectInstance::createClips() {
  for (const auto& descClip : desc_.clips()) {
    std::unique_ptr<Clip> clip = makeClip(*descClip);
    clip->owner = this;
    const ClipProperties cp = clipProperties(*descClip);
    propsets::ClipInstance ci(clip->props().handle(), PropertySet::hostSuite());
    ci.setType(kOfxTypeClip)
        .setName(descClip->name().c_str())
        .setPixelDepth(pixelDepthName(cp.depth))
        .setComponents(pixelComponentsName(cp.components))
        .setUnmappedPixelDepth(pixelDepthName(cp.depth))
        .setUnmappedComponents(pixelComponentsName(cp.components))
        .setPreMultiplication(premultiplicationFor(cp.components))
        .setPixelAspectRatio(cp.pixelAspectRatio)
        .setFrameRate(cp.frameRate)
        .setFrameRange(cp.frameRange)
        .setUnmappedFrameRate(cp.frameRate)
        .setUnmappedFrameRange(cp.frameRange)
        .setFieldOrder(cp.fieldOrder)
        .setConnected(clip->isOutput())
        .setContinuousSamples(cp.continuousSamples);
    clips_.push_back(std::move(clip));
  }
}

inline OfxStatus EffectInstance::action(const char* name, PropertySet* inArgs,
                                        PropertySet* outArgs) {
  const std::string_view sent(name ? name : "");
  beforeAction(name, inArgs, outArgs);
  OfxStatus status = kOfxStatFailed;
  {
    const InFlight inFlight(sent == kOfxImageEffectActionGetRegionOfDefinition ? this
                                                                               : nullptr);
    status = plugin_.call(name, handle(), inArgs ? inArgs->handle() : nullptr,
                          outArgs ? outArgs->handle() : nullptr);
  }
  if (actionSucceeded(status)) {
    if (sent == kOfxActionCreateInstance)
      created_ = true;
    else if (sent == kOfxActionDestroyInstance)
      created_ = false;
  }
  afterAction(name, inArgs, outArgs, status);
  return status;
}

inline OfxStatus EffectInstance::paramChanged(Param& param, const char* reason,
                                              OfxTime time, OfxPointD renderScale) {
  PropertySet begin = PropertySet::forAction(kOfxActionBeginInstanceChanged, "inArgs");
  begin.set(kOfxPropChangeReason, 0, reason);
  const OfxStatus begun = action(kOfxActionBeginInstanceChanged, &begin, nullptr);

  PropertySet changed = PropertySet::forAction(kOfxActionInstanceChanged, "inArgs");
  propsets::ActionInstanceChanged_InArgs args(changed.handle(), PropertySet::hostSuite());
  args.setType(kOfxTypeParameter)
      .setName(param.name().c_str())
      .setChangeReason(reason)
      .setTime(time)
      .setRenderScale(renderScale);
  const OfxStatus status = action(kOfxActionInstanceChanged, &changed, nullptr);

  PropertySet end = PropertySet::forAction(kOfxActionEndInstanceChanged, "inArgs");
  end.set(kOfxPropChangeReason, 0, reason);
  const OfxStatus ended = action(kOfxActionEndInstanceChanged, &end, nullptr);
  for (const OfxStatus s : {begun, status, ended})
    if (!actionSucceeded(s))
      return s;
  return status;
}

// Each clip as the host would have it, and the project's timing.
inline ClipPreferences EffectInstance::defaultClipPreferences() const {
  ClipPreferences defaults;
  for (const auto& descClip : desc_.clips()) {
    const ClipProperties cp = clipProperties(*descClip);
    defaults.clips[descClip->name()] = {cp.components, cp.depth, cp.pixelAspectRatio, {}};
  }
  defaults.frameRate = project_.frameRate;
  return defaults;
}

inline std::optional<ClipPreferences> EffectInstance::queryClipPreferences() {
  ClipPreferences answer = defaultClipPreferences();
  PropertySet& out = answer.outArgs;
  out = PropertySet::forAction(kOfxImageEffectActionGetClipPreferences, "outArgs");
  // What the host offers. The plugin replies by writing over these values, so a
  // value that comes back unchanged is not a reply at all.
  const auto offeredOutput = answer.clips.find(kOfxImageEffectOutputClipName);
  const std::string offeredPremultiplication =
      offeredOutput != answer.clips.end()
          ? premultiplicationFor(offeredOutput->second.components)
          : kOfxImageOpaque;
  out.set(kOfxImageEffectPropFrameRate, 0, answer.frameRate);
  out.set(kOfxImageClipPropFieldOrder, 0, answer.fieldOrder.c_str());
  out.set(kOfxImageClipPropContinuousSamples, 0, 0);
  out.set(kOfxImageEffectFrameVarying, 0, 0);
  out.set(kOfxImageEffectPropPreMultiplication, 0, offeredPremultiplication.c_str());
  // The per-clip preference properties include the clip name, so they aren't in
  // the metadata.
  std::vector<std::string> asked;
  for (const auto& c : clips_) {
    if (!c->isOutput() && !c->props().getInt(kOfxImageClipPropConnected))
      continue;
    const ClipPreference& offered = answer.clips.at(c->name());
    std::string comps = clipPrefComponentsProp(c->name()),
                depth = clipPrefDepthProp(c->name()), par = clipPrefPARProp(c->name());
    out.define(comps, PropertySet::Type::String, 1);
    out.define(depth, PropertySet::Type::String, 1);
    out.define(par, PropertySet::Type::Double, 1);
    out.set(comps, 0, pixelComponentsName(offered.components));
    out.set(depth, 0, pixelDepthName(offered.depth));
    out.set(par, 0, offered.pixelAspectRatio);
    if (!c->isOutput())  // OFX 1.5: the plugin's preferred colourspaces for this input
      out.define(clipPrefColourspacesProp(c->name()), PropertySet::Type::String, 0);
    asked.push_back(c->name());
  }
  if (query(kOfxImageEffectActionGetClipPreferences, nullptr, &out) != kOfxStatOK)
    return std::nullopt;  // default reply: the defaults stand

  for (const std::string& name : asked) {
    ClipPreference& wanted = answer.clips[name];
    wanted.components =
        pixelComponentsFromName(out.getString(clipPrefComponentsProp(name)))
            .value_or(wanted.components);
    wanted.depth =
        pixelDepthFromName(out.getString(clipPrefDepthProp(name))).value_or(wanted.depth);
    wanted.pixelAspectRatio =
        out.getDouble(clipPrefPARProp(name), 0, wanted.pixelAspectRatio);
    wanted.preferredColourspaces = out.getStrings(clipPrefColourspacesProp(name));
  }
  if (std::string premultiplication = out.getString(kOfxImageEffectPropPreMultiplication);
      premultiplication != offeredPremultiplication)
    answer.premultiplication = std::move(premultiplication);
  answer.frameRate = out.getDouble(kOfxImageEffectPropFrameRate, 0, answer.frameRate);
  answer.fieldOrder = out.getString(kOfxImageClipPropFieldOrder, 0, kOfxImageFieldNone);
  answer.continuousSamples = out.getInt(kOfxImageClipPropContinuousSamples, 0, 0) != 0;
  answer.frameVarying = out.getInt(kOfxImageEffectFrameVarying, 0, 0) != 0;
  return answer;
}

inline bool EffectInstance::applyClipPreferences(const ClipPreferences& preferences) {
  frameVarying_ = preferences.frameVarying;

  bool changed = false;
  // Each value goes onto the clip instance it applies to, and counts as a
  // change only where it differs from that clip's current value.
  auto applyString = [&changed](Clip& c, std::string_view prop,
                                const std::string& value) {
    if (value.empty() || c.props().getString(prop) == value)
      return;
    c.props().set(prop, 0, value.c_str());
    changed = true;
  };
  auto applyDouble = [&changed](Clip& c, std::string_view prop, double value) {
    if (c.props().getDouble(prop) == value)
      return;
    c.props().set(prop, 0, value);
    changed = true;
  };
  auto applyInt = [&changed](Clip& c, std::string_view prop, int value) {
    if (c.props().getInt(prop) == value)
      return;
    c.props().set(prop, 0, value);
    changed = true;
  };

  for (const auto& c : clips_) {
    auto it = preferences.clips.find(c->name());
    if (it == preferences.clips.end())
      continue;
    const ClipPreference& wanted = it->second;
    // A plugin's colourspace preferences are stored on the clip instance that
    // they are for, and both the plugin and the host read them back from there.
    // A later list replaces an earlier list, however many entries it held.
    c->props().reset(kOfxImageClipPropPreferredColourspaces);
    for (size_t i = 0; i < wanted.preferredColourspaces.size(); ++i)
      c->props().set(kOfxImageClipPropPreferredColourspaces, static_cast<int>(i),
                     wanted.preferredColourspaces[i].c_str());
    applyDouble(*c, kOfxImagePropPixelAspectRatio, wanted.pixelAspectRatio);
    if (wanted.components != c->components() || wanted.depth != c->depth()) {
      Logger::debug("clip {}: plugin prefers {} {}", c->name(),
                    pixelComponentsName(wanted.components), pixelDepthName(wanted.depth));
      c->props().set(kOfxImageEffectPropComponents, 0,
                     pixelComponentsName(wanted.components));
      c->props().set(kOfxImageEffectPropPixelDepth, 0, pixelDepthName(wanted.depth));
      changed = true;
    }
    // The premultiplication that the plugin may set is the output clip's. If
    // the plugin didn't set it, each clip's premultiplication follows from its
    // components.
    applyString(*c, kOfxImageEffectPropPreMultiplication,
                c->isOutput() && preferences.premultiplication
                    ? *preferences.premultiplication
                    : premultiplicationFor(wanted.components));
  }
  // The frame rate, fielding and continuous sampling the plugin returns are
  // the output clip's too.
  if (Clip* output = clip(kOfxImageEffectOutputClipName)) {
    applyDouble(*output, kOfxImageEffectPropFrameRate, preferences.frameRate);
    applyString(*output, kOfxImageClipPropFieldOrder, preferences.fieldOrder);
    applyInt(*output, kOfxImageClipPropContinuousSamples,
             preferences.continuousSamples ? 1 : 0);
  }
  return changed;
}

inline OfxRectD EffectInstance::regionOfDefinition(OfxTime time, OfxPointD renderScale) {
  PropertySet in =
      PropertySet::forAction(kOfxImageEffectActionGetRegionOfDefinition, "inArgs");
  propsets::ImageEffectActionGetRegionOfDefinition_InArgs args(in.handle(),
                                                               PropertySet::hostSuite());
  args.setTime(time).setRenderScale(renderScale);
  // The out-args start at the default, as the specification has them.
  const OfxRectD fallback = defaultRegionOfDefinition(time);
  PropertySet out =
      PropertySet::forAction(kOfxImageEffectActionGetRegionOfDefinition, "outArgs");
  const double corners[4] = {fallback.x1, fallback.y1, fallback.x2, fallback.y2};
  for (int i = 0; i < 4; ++i)
    out.set(kOfxImageEffectPropRegionOfDefinition, i, corners[i]);
  if (query(kOfxImageEffectActionGetRegionOfDefinition, &in, &out) == kOfxStatOK) {
    return {out.getDouble(kOfxImageEffectPropRegionOfDefinition, 0),
            out.getDouble(kOfxImageEffectPropRegionOfDefinition, 1),
            out.getDouble(kOfxImageEffectPropRegionOfDefinition, 2),
            out.getDouble(kOfxImageEffectPropRegionOfDefinition, 3)};
  }
  return fallback;
}

// As the specification has it for each context: in the filter, paint and
// retimer contexts the Source clip's; in the transition and general contexts
// the union of the inputs that aren't optional and of Source; in the generator
// context, or with no such input connected, the project window. An optional
// input other than Source, such as a mask, never counts.
inline OfxRectD EffectInstance::defaultRegionOfDefinition(OfxTime time) {
  const std::string& context = desc_.context();
  const bool sourceOnly = context == kOfxImageEffectContextFilter ||
                          context == kOfxImageEffectContextPaint ||
                          context == kOfxImageEffectContextRetimer;
  auto counts = [&](const Clip& c) {
    if (c.isOutput() || context == kOfxImageEffectContextGenerator)
      return false;
    if (c.name() == kOfxImageEffectSimpleSourceClipName)
      return true;
    return !sourceOnly && c.props().getInt(kOfxImageClipPropOptional, 0, 0) == 0;
  };
  OfxRectD rod{0, 0, 0, 0};
  bool any = false;
  for (const auto& c : clips_) {
    OfxRectD b{0, 0, 0, 0};
    if (!counts(*c) || !clipRegionOfDefinition(*c, time, b))
      continue;
    rod = any ? OfxRectD{std::min(rod.x1, b.x1), std::min(rod.y1, b.y1),
                         std::max(rod.x2, b.x2), std::max(rod.y2, b.y2)}
              : b;
    any = true;
  }
  if (any)
    return rod;
  return {project_.offset.x, project_.offset.y, project_.offset.x + project_.size.x,
          project_.offset.y + project_.size.y};
}

inline Identity EffectInstance::isIdentity(OfxTime time, const OfxRectI& window,
                                           OfxPointD renderScale, const char* field) {
  PropertySet in = PropertySet::forAction(kOfxImageEffectActionIsIdentity, "inArgs");
  propsets::ImageEffectActionIsIdentity_InArgs args(in.handle(),
                                                    PropertySet::hostSuite());
  args.setTime(time).setFieldToRender(field).setRenderWindow(window).setRenderScale(
      renderScale);
  // The time starts as the time asked about, so if the plugin leaves the time
  // unchanged, there is no time shift.
  PropertySet out = PropertySet::forAction(kOfxImageEffectActionIsIdentity, "outArgs");
  out.set(kOfxPropTime, 0, time);
  Identity answer;
  answer.status = action(kOfxImageEffectActionIsIdentity, &in, &out);
  answer.time = time;
  if (answer.status == kOfxStatOK) {
    answer.clip = out.getString(kOfxPropName);
    answer.time = out.getDouble(kOfxPropTime, 0, time);
  }
  return answer;
}

inline std::map<std::string, OfxRectD> EffectInstance::getRegionsOfInterest(
    OfxTime time, const OfxRectD& regionOfInterest, OfxPointD renderScale) {
  const std::array<double, 4> requested{regionOfInterest.x1, regionOfInterest.y1,
                                        regionOfInterest.x2, regionOfInterest.y2};
  PropertySet in =
      PropertySet::forAction(kOfxImageEffectActionGetRegionsOfInterest, "inArgs");
  propsets::ImageEffectActionGetRegionsOfInterest_InArgs args(in.handle(),
                                                              PropertySet::hostSuite());
  args.setTime(time)
      .setRenderScale(renderScale)
      .setRegionOfInterest(regionOfInterest)
      .setThumbnailRender("false");

  // The per-clip region properties include the clip name, so they aren't in
  // the metadata. The host must initialise each of them to the requested region
  // before the action.
  PropertySet out =
      PropertySet::forAction(kOfxImageEffectActionGetRegionsOfInterest, "outArgs");
  std::map<std::string, OfxRectD> regions;
  for (const auto& c : clips_) {
    if (c->isOutput())
      continue;
    const std::string name = clipRoIProp(c->name());
    out.define(name, PropertySet::Type::Double, 4);
    for (int i = 0; i < 4; ++i) out.set(name, i, requested[static_cast<size_t>(i)]);
    regions.emplace(c->name(), regionOfInterest);
  }
  if (query(kOfxImageEffectActionGetRegionsOfInterest, &in, &out) != kOfxStatOK)
    return regions;  // default reply: every clip keeps the requested region
  for (auto& [clipName, region] : regions) {
    const std::string name = clipRoIProp(clipName);
    region = {out.getDouble(name, 0), out.getDouble(name, 1), out.getDouble(name, 2),
              out.getDouble(name, 3)};
  }
  return regions;
}

inline std::map<std::string, std::vector<OfxRangeD>> EffectInstance::getFramesNeeded(
    OfxTime time) {
  PropertySet in = PropertySet::forAction(kOfxImageEffectActionGetFramesNeeded, "inArgs");
  propsets::ImageEffectActionGetFramesNeeded_InArgs args(in.handle(),
                                                         PropertySet::hostSuite());
  args.setTime(time).setThumbnailRender("false");

  // One 2N-dimensional property per clip, whose name includes the clip name.
  // The host initialises each property to the single frame being rendered.
  PropertySet out =
      PropertySet::forAction(kOfxImageEffectActionGetFramesNeeded, "outArgs");
  std::map<std::string, std::vector<OfxRangeD>> needed;
  for (const auto& c : clips_) {
    if (c->isOutput())
      continue;
    const std::string name = clipFrameRangeProp(c->name());
    out.define(name, PropertySet::Type::Double, 0);  // 2N: the plugin sets the length
    out.set(name, 0, time);
    out.set(name, 1, time);
    needed.emplace(c->name(), std::vector<OfxRangeD>{{time, time}});
  }
  if (query(kOfxImageEffectActionGetFramesNeeded, &in, &out) != kOfxStatOK)
    return needed;  // default reply: the single frame from every clip
  for (auto& [clipName, ranges] : needed) {
    const std::string name = clipFrameRangeProp(clipName);
    int n = 0;
    if (out.dimension(name, &n) != kOfxStatOK || n < 2)
      continue;
    if (n % 2 != 0) {
      Logger::warn(
          "clip {}: {} frame range values, which is not a whole number of "
          "ranges; ignoring the last",
          clipName, n);
      --n;
    }
    ranges.clear();
    for (int i = 0; i + 1 < n; i += 2)
      ranges.push_back({out.getDouble(name, i), out.getDouble(name, i + 1)});
  }
  return needed;
}

inline std::optional<OfxRangeD> EffectInstance::getTimeDomain() {
  PropertySet out = PropertySet::forAction(kOfxImageEffectActionGetTimeDomain, "outArgs");
  if (query(kOfxImageEffectActionGetTimeDomain, nullptr, &out) != kOfxStatOK)
    return std::nullopt;
  propsets::ImageEffectActionGetTimeDomain_OutArgs args(out.handle(),
                                                        PropertySet::hostSuite());
  return args.frameRange();
}

inline std::optional<std::string> EffectInstance::getOutputColourspace(
    const std::vector<std::string>& preferred) {
  PropertySet in =
      PropertySet::forAction(kOfxImageEffectActionGetOutputColourspace, "inArgs");
  propsets::ImageEffectActionGetOutputColourspace_InArgs args(in.handle(),
                                                              PropertySet::hostSuite());
  for (size_t i = 0; i < preferred.size(); ++i)
    args.setPreferredColourspaces(preferred[i].c_str(), static_cast<int>(i));
  PropertySet out =
      PropertySet::forAction(kOfxImageEffectActionGetOutputColourspace, "outArgs");
  if (query(kOfxImageEffectActionGetOutputColourspace, &in, &out) != kOfxStatOK)
    return std::nullopt;  // default reply: the colourspace of the first input clip
  std::string space = out.getString(kOfxImageClipPropColourspace);
  if (space.empty())
    return std::nullopt;
  return space;
}

namespace detail {

// The GPU API the host enabled, which every render action carries.
template <typename InArgs>
void setRenderDevice(InArgs& args, const RenderArgs& a) {
  args.setOpenGLEnabled(a.openGL);
  if (a.metal)
    args.setMetalEnabled(true).setMetalCommandQueue(a.metalCommandQueue);
  if (a.cuda) {
    args.setCudaEnabled(true);
    if (a.cudaStream)
      args.setCudaStream(a.cudaStream);
  }
}

// The arguments BeginSequenceRender and EndSequenceRender share.
template <typename InArgs>
PropertySet sequenceRenderArgs(const char* action, const RenderArgs& a) {
  PropertySet in = PropertySet::forAction(action, "inArgs");
  InArgs args(in.handle(), PropertySet::hostSuite());
  args.setFrameRange(a.frameRange)
      .setFrameStep(a.frameStep)
      .setIsInteractive(a.interactiveRender)
      .setRenderScale(a.renderScale)
      .setSequentialRenderStatus(a.sequentialRender)
      .setInteractiveRenderStatus(a.interactiveRender);
  setRenderDevice(args, a);
  return in;
}

}  // namespace detail

inline OfxStatus EffectInstance::beginSequenceRender(const RenderArgs& a) {
  PropertySet in =
      detail::sequenceRenderArgs<propsets::ImageEffectActionBeginSequenceRender_InArgs>(
          kOfxImageEffectActionBeginSequenceRender, a);
  return action(kOfxImageEffectActionBeginSequenceRender, &in, nullptr);
}

inline OfxStatus EffectInstance::endSequenceRender(const RenderArgs& a) {
  PropertySet in =
      detail::sequenceRenderArgs<propsets::ImageEffectActionEndSequenceRender_InArgs>(
          kOfxImageEffectActionEndSequenceRender, a);
  return action(kOfxImageEffectActionEndSequenceRender, &in, nullptr);
}

inline OfxStatus EffectInstance::render(const RenderArgs& a) {
  PropertySet in = PropertySet::forAction(kOfxImageEffectActionRender, "inArgs");
  propsets::ImageEffectActionRender_InArgs args(in.handle(), PropertySet::hostSuite());
  args.setTime(a.time)
      .setRenderWindow(a.renderWindow)
      .setRenderScale(a.renderScale)
      .setFieldToRender(a.field)
      .setSequentialRenderStatus(a.sequentialRender)
      .setInteractiveRenderStatus(a.interactiveRender)
      .setRenderQualityDraft(a.draft);
  detail::setRenderDevice(args, a);
  return action(kOfxImageEffectActionRender, &in, nullptr);
}

// ---------------------------------------------------------------------------
// Plugin actions that produce a descriptor
// ---------------------------------------------------------------------------

inline std::unique_ptr<EffectDescriptor> Plugin::describe() {
  if (!loaded_)
    throw std::runtime_error(id() + ": describe before load");
  auto desc = std::make_unique<EffectDescriptor>(*this, nullptr, "");
  requireSuccess(call(kOfxActionDescribe, desc->handle(), nullptr, nullptr),
                 id() + ": describe failed");
  return desc;
}

inline std::unique_ptr<EffectDescriptor> Plugin::describeInContext(
    const EffectDescriptor& global, const std::string& context) {
  if (!loaded_)
    throw std::runtime_error(id() + ": describe in context before load");
  auto desc = std::make_unique<EffectDescriptor>(*this, &global, context);
  PropertySet inArgs =
      PropertySet::forAction(kOfxImageEffectActionDescribeInContext, "inArgs");
  inArgs.set(kOfxImageEffectPropContext, 0, context.c_str());
  requireSuccess(call(kOfxImageEffectActionDescribeInContext, desc->handle(),
                      inArgs.handle(), nullptr),
                 id() + ": describe in context " + context + " failed");
  return desc;
}

// ---------------------------------------------------------------------------
// OfxImageEffectSuiteV1
// ---------------------------------------------------------------------------

namespace detail {

// Image memory a plugin allocates for its own scratch use: a plain heap block,
// with the handle pointing at it.
struct MemoryBlock {
  explicit MemoryBlock(size_t nBytes) : data(nBytes ? nBytes : 1) {}
  std::vector<std::byte> data;
};

// The entry points of this suite and the parameter suite are noexcept, and
// each entry point that does any work runs that work through callAtCBoundary.
// An exception from the host's own EffectInstance hooks, the logger or an
// allocation then reaches the plugin as a status, never as an unwind. A null
// handle, or a null pointer for a returned value where the specification
// doesn't make that pointer optional, gives kOfxStatErrBadHandle.

inline OfxStatus getPropertySet(OfxImageEffectHandle effect,
                                OfxPropertySetHandle* out) noexcept {
  return callAtCBoundary([&] {
    if (!effect || !out)
      return kOfxStatErrBadHandle;
    *out = EffectBase::from(effect)->props().handle();
    return kOfxStatOK;
  });
}

inline OfxStatus getParamSet(OfxImageEffectHandle effect,
                             OfxParamSetHandle* out) noexcept {
  return callAtCBoundary([&] {
    if (!effect || !out)
      return kOfxStatErrBadHandle;
    *out = EffectBase::from(effect)->paramSetHandle();
    return kOfxStatOK;
  });
}

inline OfxStatus clipDefine(OfxImageEffectHandle effect, const char* name,
                            OfxPropertySetHandle* props) noexcept {
  return callAtCBoundary([&] {
    auto* e = EffectBase::from(effect);
    if (!e || !name)
      return kOfxStatErrBadHandle;
    if (e->isInstance())
      return kOfxStatErrBadHandle;  // clips are defined in DescribeInContext only
    auto* desc = static_cast<EffectDescriptor*>(e);
    Clip* c = desc->clip(name);
    if (!c)
      c = desc->defineClip(name);
    if (props)
      *props = c->props().handle();
    return kOfxStatOK;
  });
}

inline OfxStatus clipGetHandle(OfxImageEffectHandle effect, const char* name,
                               OfxImageClipHandle* clip,
                               OfxPropertySetHandle* props) noexcept {
  return callAtCBoundary([&] {
    auto* e = EffectBase::from(effect);
    if (!e || !name)
      return kOfxStatErrBadHandle;
    Clip* c = e->clip(name);
    if (!c)
      return kOfxStatErrUnknown;
    if (clip)
      *clip = c->handle();
    if (props)
      *props = c->props().handle();
    return kOfxStatOK;
  });
}

inline OfxStatus clipGetPropertySet(OfxImageClipHandle clip,
                                    OfxPropertySetHandle* props) noexcept {
  return callAtCBoundary([&] {
    if (!clip || !props)
      return kOfxStatErrBadHandle;
    *props = Clip::from(clip)->props().handle();
    return kOfxStatOK;
  });
}

inline OfxStatus clipGetImage(OfxImageClipHandle clip, OfxTime time,
                              const OfxRectD* region,
                              OfxPropertySetHandle* image) noexcept {
  return callAtCBoundary([&] {
    Clip* c = Clip::from(clip);
    if (!c || !c->owner || !image)
      return kOfxStatErrBadHandle;
    Image* img = c->owner->fetchImage(*c, time, region);
    if (!img) {
      Logger::debug("clipGetImage on unconnected clip {}", c->name());
      return kOfxStatFailed;
    }
    *image = img->handle();
    return kOfxStatOK;
  });
}

inline OfxStatus clipReleaseImage(OfxPropertySetHandle imageHandle) noexcept {
  return callAtCBoundary([&] {
    if (!imageHandle)
      return kOfxStatErrBadHandle;
    Image* image = Image::from(imageHandle);
    if (!image->clip || !image->clip->owner)
      return kOfxStatErrBadHandle;
    Strings::changed(imageHandle);  // strings read from the image expire too
    image->clip->owner->releaseImage(*image);
    return kOfxStatOK;
  });
}

inline OfxStatus clipGetRegionOfDefinition(OfxImageClipHandle clip, OfxTime time,
                                           OfxRectD* bounds) noexcept {
  return callAtCBoundary([&] {
    Clip* c = Clip::from(clip);
    if (!c || !c->owner || !bounds)
      return kOfxStatErrBadHandle;
    return c->owner->clipRegionOfDefinition(*c, time, *bounds) ? kOfxStatOK
                                                               : kOfxStatFailed;
  });
}

// Returns yes or no rather than a status, so an exception counts as no,
// meaning carry on.
inline int abortRequested(OfxImageEffectHandle effect) noexcept {
  try {
    auto* e = EffectBase::from(effect);
    return e && e->isInstance() && static_cast<EffectInstance*>(e)->abort() ? 1 : 0;
  } catch (...) {
    logCurrentException("abort");
    return 0;
  }
}

// If the host can't meet a request, the handle is null and the status is
// kOfxStatErrMemory, whether the allocator refused the request or the size was
// larger than any block can hold.
inline OfxStatus imageMemoryAlloc(OfxImageEffectHandle, size_t nBytes,
                                  OfxImageMemoryHandle* handle) noexcept {
  if (!handle)
    return kOfxStatErrBadHandle;
  *handle = nullptr;
  return callAtCBoundary(
      [&] {
        *handle = reinterpret_cast<OfxImageMemoryHandle>(
            std::make_unique<MemoryBlock>(nBytes).release());
        return kOfxStatOK;
      },
      kOfxStatErrMemory);
}

inline OfxStatus imageMemoryFree(OfxImageMemoryHandle handle) noexcept {
  if (!handle)
    return kOfxStatErrBadHandle;
  return callAtCBoundary([&] {
    delete reinterpret_cast<MemoryBlock*>(handle);
    return kOfxStatOK;
  });
}

// A bad handle leaves the pointer null, as the specification requires.
inline OfxStatus imageMemoryLock(OfxImageMemoryHandle handle, void** ptr) noexcept {
  if (!ptr)
    return kOfxStatErrBadHandle;
  *ptr = handle ? reinterpret_cast<MemoryBlock*>(handle)->data.data() : nullptr;
  return handle ? kOfxStatOK : kOfxStatErrBadHandle;
}

inline OfxStatus imageMemoryUnlock(OfxImageMemoryHandle) noexcept { return kOfxStatOK; }

// ---------------------------------------------------------------------------
// OfxParameterSuiteV1
// ---------------------------------------------------------------------------

inline OfxStatus paramDefine(OfxParamSetHandle set, const char* type, const char* name,
                             OfxPropertySetHandle* props) noexcept {
  return callAtCBoundary([&] {
    auto* ps = ParamSet::from(set);
    if (!ps || !type || !name)
      return kOfxStatErrBadHandle;
    if (ps->owner()->isInstance())
      return kOfxStatErrBadHandle;
    if (ps->find(name))
      return kOfxStatErrExists;
    if (!paramKind(type)) {
      Logger::warn("paramDefine {}: unknown parameter type {}", name, type);
      return kOfxStatErrUnknown;
    }
    Param* p = static_cast<EffectDescriptor*>(ps->owner())->defineParam(type, name);
    if (props)
      *props = p->props().handle();
    return kOfxStatOK;
  });
}

inline OfxStatus paramGetHandle(OfxParamSetHandle set, const char* name,
                                OfxParamHandle* param,
                                OfxPropertySetHandle* props) noexcept {
  return callAtCBoundary([&] {
    auto* ps = ParamSet::from(set);
    if (!ps || !name)
      return kOfxStatErrBadHandle;
    Param* p = ps->find(name);
    if (!p)
      return kOfxStatErrUnknown;
    if (param)
      *param = p->handle();
    if (props)
      *props = p->props().handle();
    return kOfxStatOK;
  });
}

inline OfxStatus paramSetGetPropertySet(OfxParamSetHandle set,
                                        OfxPropertySetHandle* props) noexcept {
  return callAtCBoundary([&] {
    if (!set || !props)
      return kOfxStatErrBadHandle;
    *props = ParamSet::from(set)->props().handle();
    return kOfxStatOK;
  });
}

inline OfxStatus paramGetPropertySet(OfxParamHandle param,
                                     OfxPropertySetHandle* props) noexcept {
  return callAtCBoundary([&] {
    if (!param || !props)
      return kOfxStatErrBadHandle;
    *props = Param::from(param)->props().handle();
    return kOfxStatOK;
  });
}

// The largest number of values a parameter has: the four of an RGBA colour.
inline constexpr size_t kMaxParamArity = 4;
constexpr bool paramAritiesFit() {
  for (const auto& k : kParamKinds)
    if (static_cast<size_t>(k.arity) > kMaxParamArity)
      return false;
  return true;
}
static_assert(paramAritiesFit());

// Fills the varargs, which are pointers to the param's value type, from v, the
// param's value at some time. Every pointer is checked before any value is
// written, and a null pointer gives kOfxStatErrBadHandle.
inline OfxStatus readValues(const Param* p, const ParamValue& v, va_list args) {
  const auto arity = static_cast<size_t>(p->arity());
  switch (p->kind()) {
    case Param::Kind::Double: {
      std::array<double*, kMaxParamArity> out{};
      for (size_t i = 0; i < arity; ++i) {
        out[i] = va_arg(args, double*);
        if (!out[i])
          return kOfxStatErrBadHandle;
      }
      for (size_t i = 0; i < arity; ++i)
        *out[i] = i < v.doubles.size() ? v.doubles[i] : 0.0;
      break;
    }
    case Param::Kind::Int: {
      std::array<int*, kMaxParamArity> out{};
      for (size_t i = 0; i < arity; ++i) {
        out[i] = va_arg(args, int*);
        if (!out[i])
          return kOfxStatErrBadHandle;
      }
      for (size_t i = 0; i < arity; ++i) *out[i] = i < v.ints.size() ? v.ints[i] : 0;
      break;
    }
    case Param::Kind::String: {
      char** out = va_arg(args, char**);
      if (!out)
        return kOfxStatErrBadHandle;
      *out = const_cast<char*>(p->holdString(v));
      break;
    }
    case Param::Kind::Bytes: {
      auto* out = va_arg(args, OfxBytes*);
      if (!out)
        return kOfxStatErrBadHandle;
      out->data = reinterpret_cast<const unsigned char*>(p->holdString(v));
      out->length = v.str.size();
      break;
    }
    case Param::Kind::None:
      return kOfxStatErrBadHandle;
  }
  return kOfxStatOK;
}

// Reads the varargs, which are values of the param's value type, into v.
inline OfxStatus writeValues(const Param* p, va_list args, ParamValue& v) {
  switch (p->kind()) {
    case Param::Kind::Double:
      v.doubles.resize(p->arity());
      for (double& d : v.doubles) d = va_arg(args, double);
      break;
    case Param::Kind::Int:
      v.ints.resize(p->arity());
      for (int& i : v.ints) i = va_arg(args, int);
      break;
    case Param::Kind::String: {
      const char* s = va_arg(args, const char*);
      if (Strings::expired(s)) {
        Logger::warn("param {}: refused a string the host had already expired",
                     p->name());
        return kOfxStatErrValue;
      }
      v.str = s ? s : "";
      break;
    }
    case Param::Kind::Bytes: {
      const auto* in = va_arg(args, const OfxBytes*);
      if (!in)
        return kOfxStatErrBadHandle;
      if (!in->data && in->length)
        return kOfxStatErrValue;
      const char* data = reinterpret_cast<const char*>(in->data);
      if (Strings::expired(data)) {
        Logger::warn("param {}: refused bytes the host had already expired", p->name());
        return kOfxStatErrValue;
      }
      v.str.assign(data ? data : "", in->length);
      break;
    }
    case Param::Kind::None:
      return kOfxStatErrBadHandle;
  }
  return kOfxStatOK;
}

// The variadic entry points start and end their argument lists outside the
// guarded body, so that the list is ended however the body exits.

// A get call: writes the result of value(p) through the varargs.
template <typename Value>
OfxStatus getParam(OfxParamHandle param, va_list args, Value value) noexcept {
  return callAtCBoundary([&] {
    if (!param)
      return kOfxStatErrBadHandle;
    Param* p = Param::from(param);
    return readValues(p, value(*p), args);
  });
}

// A set call: reads a value from the varargs and has set(p, v) store it.
template <typename Set>
OfxStatus setParam(OfxParamHandle param, va_list args, Set set) noexcept {
  return callAtCBoundary([&] {
    if (!param)
      return kOfxStatErrBadHandle;
    Param* p = Param::from(param);
    ParamValue v;
    const OfxStatus read = writeValues(p, args, v);
    if (read == kOfxStatOK) {
      Strings::changed(p);
      set(*p, v);
    }
    return read;
  });
}

inline OfxStatus paramGetValue(OfxParamHandle param, ...) noexcept {
  va_list args;
  va_start(args, param);
  const OfxStatus s = getParam(param, args, [](const Param& p) { return p.value(); });
  va_end(args);
  return s;
}

inline OfxStatus paramGetValueAtTime(OfxParamHandle param, OfxTime time, ...) noexcept {
  va_list args;
  va_start(args, time);
  const OfxStatus s =
      getParam(param, args, [time](const Param& p) { return p.value(time); });
  va_end(args);
  return s;
}

inline OfxStatus paramGetDerivative(OfxParamHandle param, OfxTime time, ...) noexcept {
  va_list args;
  va_start(args, time);
  const OfxStatus s =
      getParam(param, args, [time](const Param& p) { return p.derivative(time); });
  va_end(args);
  return s;
}

inline OfxStatus paramGetIntegral(OfxParamHandle param, OfxTime t1, OfxTime t2,
                                  ...) noexcept {
  va_list args;
  va_start(args, t2);
  const OfxStatus s =
      getParam(param, args, [=](const Param& p) { return p.integral(t1, t2); });
  va_end(args);
  return s;
}

inline OfxStatus paramSetValue(OfxParamHandle param, ...) noexcept {
  va_list args;
  va_start(args, param);
  const OfxStatus s =
      setParam(param, args, [](Param& p, const ParamValue& v) { p.setValue(v); });
  va_end(args);
  return s;
}

inline OfxStatus paramSetValueAtTime(OfxParamHandle param, OfxTime time, ...) noexcept {
  va_list args;
  va_start(args, time);
  const OfxStatus s = setParam(
      param, args, [time](Param& p, const ParamValue& v) { p.setValueAtTime(time, v); });
  va_end(args);
  return s;
}

inline OfxStatus paramGetNumKeys(OfxParamHandle param, unsigned int* n) noexcept {
  return callAtCBoundary([&] {
    if (!param || !n)
      return kOfxStatErrBadHandle;
    *n = Param::from(param)->numKeys();
    return kOfxStatOK;
  });
}

inline OfxStatus paramGetKeyTime(OfxParamHandle param, unsigned int nth,
                                 OfxTime* time) noexcept {
  return callAtCBoundary([&] {
    if (!param || !time)
      return kOfxStatErrBadHandle;
    return Param::from(param)->keyTime(nth, *time) ? kOfxStatOK : kOfxStatErrBadIndex;
  });
}

inline OfxStatus paramGetKeyIndex(OfxParamHandle param, OfxTime time, int direction,
                                  int* index) noexcept {
  return callAtCBoundary([&] {
    if (!param || !index)
      return kOfxStatErrBadHandle;
    return Param::from(param)->keyIndex(time, direction, *index) ? kOfxStatOK
                                                                 : kOfxStatFailed;
  });
}

inline OfxStatus paramDeleteKey(OfxParamHandle param, OfxTime time) noexcept {
  return callAtCBoundary([&] {
    if (!param)
      return kOfxStatErrBadHandle;
    Strings::changed(Param::from(param));
    return Param::from(param)->deleteKey(time) ? kOfxStatOK : kOfxStatErrBadIndex;
  });
}

inline OfxStatus paramDeleteAllKeys(OfxParamHandle param) noexcept {
  return callAtCBoundary([&] {
    if (!param)
      return kOfxStatErrBadHandle;
    Strings::changed(Param::from(param));
    Param::from(param)->deleteAllKeys();
    return kOfxStatOK;
  });
}

inline OfxStatus paramCopy(OfxParamHandle to, OfxParamHandle from, OfxTime dstOffset,
                           const OfxRangeD* frameRange) noexcept {
  return callAtCBoundary([&] {
    if (!to || !from)
      return kOfxStatErrBadHandle;
    Param *dst = Param::from(to), *src = Param::from(from);
    if (dst->kind() != src->kind() || dst->arity() != src->arity())
      return kOfxStatErrValue;
    Strings::changed(dst);
    dst->copyFrom(*src, dstOffset, frameRange);
    return kOfxStatOK;
  });
}

inline OfxStatus paramEditBegin(OfxParamSetHandle set, const char*) noexcept {
  return set ? kOfxStatOK : kOfxStatErrBadHandle;
}
inline OfxStatus paramEditEnd(OfxParamSetHandle set) noexcept {
  return set ? kOfxStatOK : kOfxStatErrBadHandle;
}

}  // namespace detail

// The image effect suite implemented on the model above. The entry points used
// while describing act on the descriptor, and the entry points used on an
// instance dispatch through EffectInstance's hooks.
inline const OfxImageEffectSuiteV1* effectSuite() {
  static const OfxImageEffectSuiteV1 suite = {
      detail::getPropertySet,     detail::getParamSet,
      detail::clipDefine,         detail::clipGetHandle,
      detail::clipGetPropertySet, detail::clipGetImage,
      detail::clipReleaseImage,   detail::clipGetRegionOfDefinition,
      detail::abortRequested,     detail::imageMemoryAlloc,
      detail::imageMemoryFree,    detail::imageMemoryLock,
      detail::imageMemoryUnlock,
  };
  return &suite;
}

// The parameter suite implemented on Param's value store, including keys.
//
// Every entry point treats the handles it is given as a ParamSet or a Param, so
// this suite and EffectBase::paramSetHandle() must be replaced together. A host
// with its own parameter system overrides paramSetHandle() on its instances, to
// give a plugin the host's own parameter set, and registers its own
// OfxParameterSuiteV1 under kOfxParameterSuite in place of this suite.
// Describing still uses Param. Plugin::describeInContext() makes a plain
// EffectDescriptor, so the plugin defines Params, and the host builds its own
// parameters from the property sets of those Params. The host's suite passes
// any handle that isn't its own on to the entry points here. An instance still
// makes one Param for each definition. After that, nothing reads those Params
// except EffectInstance::paramChanged(), which takes a Param for its name.
inline const OfxParameterSuiteV1* paramSuite() {
  static const OfxParameterSuiteV1 suite = {
      detail::paramDefine,
      detail::paramGetHandle,
      detail::paramSetGetPropertySet,
      detail::paramGetPropertySet,
      detail::paramGetValue,
      detail::paramGetValueAtTime,
      detail::paramGetDerivative,
      detail::paramGetIntegral,
      detail::paramSetValue,
      detail::paramSetValueAtTime,
      detail::paramGetNumKeys,
      detail::paramGetKeyTime,
      detail::paramGetKeyIndex,
      detail::paramDeleteKey,
      detail::paramDeleteAllKeys,
      detail::paramCopy,
      detail::paramEditBegin,
      detail::paramEditEnd,
  };
  return &suite;
}

}  // namespace openfx::host
