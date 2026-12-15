// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

// Plugin-side wrappers over OfxParameterSuiteV1: a parameter set, and one class
// per parameter type, whose getValue and setValue pass exactly the C types that
// the suite's varargs entry points expect. Each wrapper takes its suites from a
// SuiteContainer or as raw suite pointers, and copies the pointers it needs.

#include <ofxCore.h>
#include <ofxImageEffect.h>
#include <ofxParam.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdio>
#include <exception>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "openfx/ofxExceptions.h"
#include "openfx/ofxPropsAccess.h"
#include "openfx/ofxSuites.h"
#include "openfx/ofxVisibility.h"
#include "openfx/plugin/ofxPropSetAccessors.h"

OPENFX_HIDDEN_BEGIN

namespace openfx::plugin {

namespace detail {

// The two handles every parameter wrapper needs, fetched together.
struct ParamHandles {
  OfxParamHandle param;
  OfxPropertySetHandle propSet;
};

inline const OfxParameterSuiteV1* requireParamSuite(const OfxParameterSuiteV1* suite) {
  if (!suite)
    throw SuiteNotFoundException(kOfxStatErrMissingHostFeature, kOfxParameterSuite);
  return suite;
}

inline void checkParamStatus(OfxStatus status, const char* what) {
  if (status != kOfxStatOK)
    throw OfxException(status, what);
}

inline ParamHandles fetchParam(const OfxParameterSuiteV1* suite, OfxParamSetHandle set,
                               std::string_view name) {
  ParamHandles handles{};
  checkParamStatus(suite->paramGetHandle(set, std::string(name).c_str(), &handles.param,
                                         &handles.propSet),
                   "paramGetHandle");
  return handles;
}

// Whether a parameter's property set has kOfxParamPropDefaultCoordinateSystem,
// which only the double parameters' sets have.
template <class Accessor, class = void>
inline constexpr bool hasDefaultCoordinateSystem = false;
template <class Accessor>
inline constexpr bool hasDefaultCoordinateSystem<
    Accessor, std::void_t<decltype(std::declval<Accessor>().defaultCoordinateSystem())>> =
    true;

inline ParamHandles paramPropSet(const OfxParameterSuiteV1* suite, OfxParamHandle param) {
  ParamHandles handles{param, nullptr};
  checkParamStatus(suite->paramGetPropertySet(param, &handles.propSet),
                   "paramGetPropertySet");
  return handles;
}

}  // namespace detail

// A parameter of any type, with its handle, its property set, and the keyframe
// and copy operations that do not depend on the value type. The handles belong
// to the effect, so nothing is released here.
class ParamBase {
 public:
  // Fetch a parameter instance by name from a parameter set.
  ParamBase(OfxParamSetHandle set, std::string_view name, const SuiteContainer& suites)
      : ParamBase(set, name, suites.get<OfxParameterSuiteV1>(),
                  suites.get<OfxPropertySuiteV1>()) {}
  ParamBase(OfxParamSetHandle set, std::string_view name,
            const OfxParameterSuiteV1* paramSuite, const OfxPropertySuiteV1* propSuite)
      : ParamBase(detail::fetchParam(detail::requireParamSuite(paramSuite), set, name),
                  paramSuite, propSuite) {}

  // Wrap a parameter handle the caller already has.
  ParamBase(OfxParamHandle param, const SuiteContainer& suites)
      : ParamBase(param, suites.get<OfxParameterSuiteV1>(),
                  suites.get<OfxPropertySuiteV1>()) {}
  ParamBase(OfxParamHandle param, const OfxParameterSuiteV1* paramSuite,
            const OfxPropertySuiteV1* propSuite)
      : ParamBase(detail::paramPropSet(detail::requireParamSuite(paramSuite), param),
                  paramSuite, propSuite) {}

  OfxParamHandle handle() const { return param_; }
  OfxPropertySetHandle propertySetHandle() const { return propSet_; }

  PropertyAccessor& props() { return props_; }
  const PropertyAccessor& props() const { return props_; }

  CStringView name() const { return props_.get<PropId::OfxPropName>(); }

  // The kOfxParamType* string this parameter was defined with.
  CStringView type() const { return props_.get<PropId::OfxParamPropType>(); }

  // Typed view of the properties that every parameter has, whatever its type:
  // the label, hint, whether the parameter is enabled or secret, and the rest of
  // the ParamCommon group. A typed parameter's accessor() has these too.
  propsets::ParamCommon common() const { return propsets::ParamCommon(props_); }

  unsigned numKeys() const {
    unsigned n = 0;
    detail::checkParamStatus(paramSuite_->paramGetNumKeys(param_, &n), "paramGetNumKeys");
    return n;
  }

  OfxTime keyTime(unsigned index) const {
    OfxTime time = 0;
    detail::checkParamStatus(paramSuite_->paramGetKeyTime(param_, index, &time),
                             "paramGetKeyTime");
    return time;
  }

  // Index of the key at (direction 0), after (> 0) or before (< 0) `time`,
  // or -1 if there is none.
  int keyIndex(OfxTime time, int direction) const {
    int index = -1;
    OfxStatus status = paramSuite_->paramGetKeyIndex(param_, time, direction, &index);
    if (status == kOfxStatFailed)
      return -1;
    detail::checkParamStatus(status, "paramGetKeyIndex");
    return index;
  }

  void deleteKey(OfxTime time) {
    detail::checkParamStatus(paramSuite_->paramDeleteKey(param_, time), "paramDeleteKey");
  }

  void deleteAllKeys() {
    detail::checkParamStatus(paramSuite_->paramDeleteAllKeys(param_),
                             "paramDeleteAllKeys");
  }

  // Copy value and animation from another parameter of the same type. `range`
  // limits which keys are copied; null copies all of them.
  void copyFrom(const ParamBase& from, OfxTime offset, const OfxRangeD* range = nullptr) {
    detail::checkParamStatus(paramSuite_->paramCopy(param_, from.param_, offset, range),
                             "paramCopy");
  }

 protected:
  // Value access. Each typed parameter calls these with exactly the C types
  // the suite's varargs expect: double*, int* or char** to read, and double,
  // int or const char* to write.
  template <typename... Args>
  void getValues(Args*... out) const {
    detail::checkParamStatus(paramSuite_->paramGetValue(param_, out...), "paramGetValue");
  }

  template <typename... Args>
  void getValuesAtTime(OfxTime time, Args*... out) const {
    detail::checkParamStatus(paramSuite_->paramGetValueAtTime(param_, time, out...),
                             "paramGetValueAtTime");
  }

  template <typename... Args>
  void getDerivatives(OfxTime time, Args*... out) const {
    detail::checkParamStatus(paramSuite_->paramGetDerivative(param_, time, out...),
                             "paramGetDerivative");
  }

  template <typename... Args>
  void getIntegrals(OfxTime time1, OfxTime time2, Args*... out) const {
    detail::checkParamStatus(paramSuite_->paramGetIntegral(param_, time1, time2, out...),
                             "paramGetIntegral");
  }

  template <typename... Args>
  void setValues(Args... values) {
    detail::checkParamStatus(paramSuite_->paramSetValue(param_, values...),
                             "paramSetValue");
  }

  template <typename... Args>
  void setValuesAtTime(OfxTime time, Args... values) {
    detail::checkParamStatus(paramSuite_->paramSetValueAtTime(param_, time, values...),
                             "paramSetValueAtTime");
  }

  // The default's values, as the C types that the value calls take.
  template <typename T, size_t N>
  std::array<T, N> defaults() const {
    std::array<T, N> values{};
    props_.getRawN(kOfxParamPropDefault, static_cast<int>(N), values.data());
    return values;
  }
  // The default of a parameter whose value is a struct, such as OfxPointD.
  template <typename S>
  S defaultStruct() const {
    using Struct = openfx::detail::ValueStruct<S>;
    return openfx::detail::toStruct<S>(
        defaults<typename Struct::type, static_cast<size_t>(Struct::size)>());
  }
  std::string defaultString() const {
    return std::string(props_.getRaw<const char*>(kOfxParamPropDefault));
  }

 private:
  ParamBase(detail::ParamHandles handles, const OfxParameterSuiteV1* paramSuite,
            const OfxPropertySuiteV1* propSuite)
      : paramSuite_(paramSuite), param_(handles.param), propSet_(handles.propSet),
        props_(handles.propSet, propSuite) {}

  const OfxParameterSuiteV1* paramSuite_;
  OfxParamHandle param_;
  OfxPropertySetHandle propSet_;
  PropertyAccessor props_;
};

// A parameter of a known type, which adds the generated property accessor for
// that type's property set. Derived is the parameter class. Each of its
// constructors rejects a parameter that is not of its kParamType with
// kOfxStatErrValue. The suite's value calls take whatever C types the caller
// passes, so if an RGBA parameter were wrapped as a DoubleParam, the host would
// write four doubles where there is room for one.
template <class Derived, class AccessorT>
class TypedParam : public ParamBase {
 public:
  using Accessor = AccessorT;

  // Public, because a parameter class inherits these constructors with the
  // access they have here. Private constructors with Derived as a friend would
  // leave the parameter class with no constructor it could use.
  // NOLINTBEGIN(bugprone-crtp-constructor-accessibility)
  TypedParam(OfxParamSetHandle set, std::string_view name, const SuiteContainer& suites)
      : ParamBase(set, name, suites) {
    checkType();
  }
  TypedParam(OfxParamSetHandle set, std::string_view name,
             const OfxParameterSuiteV1* paramSuite, const OfxPropertySuiteV1* propSuite)
      : ParamBase(set, name, paramSuite, propSuite) {
    checkType();
  }
  TypedParam(OfxParamHandle param, const SuiteContainer& suites)
      : ParamBase(param, suites) {
    checkType();
  }
  TypedParam(OfxParamHandle param, const OfxParameterSuiteV1* paramSuite,
             const OfxPropertySuiteV1* propSuite)
      : ParamBase(param, paramSuite, propSuite) {
    checkType();
  }
  // NOLINTEND(bugprone-crtp-constructor-accessibility)

  // Typed view of this parameter's properties.
  Accessor accessor() const { return Accessor(props()); }

  // Sets the value at the current time to the parameter's default, from
  // getDefault(), as setValue() does, so any keyframes stay. The specification
  // doesn't say whether resetting a parameter removes its animation, and a
  // plugin can't find out what its host does, so this leaves the keyframes
  // alone. A plugin that wants them gone calls deleteAllKeys() first.
  //
  // A double parameter's default may be normalised to the project's size, and
  // is then in other coordinates from the value, so for one of those this
  // throws OfxException with kOfxStatErrValue.
  void resetToDefault() {
    if constexpr (detail::hasDefaultCoordinateSystem<Accessor>) {
      if (accessor().soft().defaultCoordinateSystem() == kOfxParamCoordinatesNormalised)
        throw OfxException(kOfxStatErrValue,
                           format("parameter {} has a normalised default", name()));
    }
    auto& self = static_cast<Derived&>(*this);
    self.setValue(self.getDefault());
  }

 private:
  void checkType() const {
    static_assert(std::is_base_of_v<TypedParam, Derived>,
                  "Derived must be the parameter class deriving from this TypedParam");
    const CStringView actual = type();
    if (actual == Derived::kParamType)
      return;
    throw OfxException(
        kOfxStatErrValue,
        format("parameter {} is {}, not {}", name().c_str(),
               actual.empty() ? "of no type" : actual.c_str(), Derived::kParamType));
  }
};

// A parameter whose value is one int: integer and choice parameters.
template <class Derived, class AccessorT>
class IntValuedParam  // NOLINT(bugprone-crtp-constructor-accessibility): as TypedParam
    : public TypedParam<Derived, AccessorT> {
 public:
  using TypedParam<Derived, AccessorT>::TypedParam;

  int getValue() const {
    int v = 0;
    this->getValues(&v);
    return v;
  }
  int getValueAtTime(OfxTime time) const {
    int v = 0;
    this->getValuesAtTime(time, &v);
    return v;
  }
  void setValue(int v) { this->setValues(v); }
  void setValueAtTime(OfxTime time, int v) { this->setValuesAtTime(time, v); }
  int getDefault() const { return this->template defaults<int, 1>()[0]; }
};

// A parameter whose value is a string: string, string-choice and custom
// parameters.
template <class Derived, class AccessorT>
class StringValuedParam  // NOLINT(bugprone-crtp-constructor-accessibility): as TypedParam
    : public TypedParam<Derived, AccessorT> {
 public:
  using TypedParam<Derived, AccessorT>::TypedParam;

  std::string getValue() const {
    char* v = nullptr;
    this->getValues(&v);
    return v ? v : "";
  }
  std::string getValueAtTime(OfxTime time) const {
    char* v = nullptr;
    this->getValuesAtTime(time, &v);
    return v ? v : "";
  }
  void setValue(const std::string& v) { this->setValues(v.c_str()); }
  void setValueAtTime(OfxTime time, const std::string& v) {
    this->setValuesAtTime(time, v.c_str());
  }
  std::string getDefault() const { return this->defaultString(); }
};

class DoubleParam : public TypedParam<DoubleParam, propsets::ParamDouble> {
 public:
  using TypedParam::TypedParam;
  static constexpr const char* kParamType = kOfxParamTypeDouble;

  double getValue() const {
    double v = 0;
    getValues(&v);
    return v;
  }
  double getValueAtTime(OfxTime time) const {
    double v = 0;
    getValuesAtTime(time, &v);
    return v;
  }
  void setValue(double v) { setValues(v); }
  double getDefault() const { return defaults<double, 1>()[0]; }
  void setValueAtTime(OfxTime time, double v) { setValuesAtTime(time, v); }
  double getDerivative(OfxTime time) const {
    double v = 0;
    getDerivatives(time, &v);
    return v;
  }
  double getIntegral(OfxTime time1, OfxTime time2) const {
    double v = 0;
    getIntegrals(time1, time2, &v);
    return v;
  }
};

class Double2DParam : public TypedParam<Double2DParam, propsets::ParamDouble2D> {
 public:
  using TypedParam::TypedParam;
  static constexpr const char* kParamType = kOfxParamTypeDouble2D;

  OfxPointD getValue() const {
    OfxPointD v{};
    getValues(&v.x, &v.y);
    return v;
  }
  OfxPointD getValueAtTime(OfxTime time) const {
    OfxPointD v{};
    getValuesAtTime(time, &v.x, &v.y);
    return v;
  }
  void setValue(OfxPointD v) { setValues(v.x, v.y); }
  OfxPointD getDefault() const { return defaultStruct<OfxPointD>(); }
  void setValueAtTime(OfxTime time, OfxPointD v) { setValuesAtTime(time, v.x, v.y); }
  OfxPointD getDerivative(OfxTime time) const {
    OfxPointD v{};
    getDerivatives(time, &v.x, &v.y);
    return v;
  }
  OfxPointD getIntegral(OfxTime time1, OfxTime time2) const {
    OfxPointD v{};
    getIntegrals(time1, time2, &v.x, &v.y);
    return v;
  }
};

class Double3DParam : public TypedParam<Double3DParam, propsets::ParamDouble3D> {
 public:
  using TypedParam::TypedParam;
  static constexpr const char* kParamType = kOfxParamTypeDouble3D;

  Ofx3DPointD getValue() const {
    Ofx3DPointD v{};
    getValues(&v.x, &v.y, &v.z);
    return v;
  }
  Ofx3DPointD getValueAtTime(OfxTime time) const {
    Ofx3DPointD v{};
    getValuesAtTime(time, &v.x, &v.y, &v.z);
    return v;
  }
  void setValue(const Ofx3DPointD& v) { setValues(v.x, v.y, v.z); }
  Ofx3DPointD getDefault() const { return defaultStruct<Ofx3DPointD>(); }
  void setValueAtTime(OfxTime time, const Ofx3DPointD& v) {
    setValuesAtTime(time, v.x, v.y, v.z);
  }
  Ofx3DPointD getDerivative(OfxTime time) const {
    Ofx3DPointD v{};
    getDerivatives(time, &v.x, &v.y, &v.z);
    return v;
  }
  Ofx3DPointD getIntegral(OfxTime time1, OfxTime time2) const {
    Ofx3DPointD v{};
    getIntegrals(time1, time2, &v.x, &v.y, &v.z);
    return v;
  }
};

class IntParam : public IntValuedParam<IntParam, propsets::ParamInteger> {
 public:
  using IntValuedParam::IntValuedParam;
  static constexpr const char* kParamType = kOfxParamTypeInteger;
};

class Int2DParam : public TypedParam<Int2DParam, propsets::ParamInteger2D> {
 public:
  using TypedParam::TypedParam;
  static constexpr const char* kParamType = kOfxParamTypeInteger2D;

  OfxPointI getValue() const {
    OfxPointI v{};
    getValues(&v.x, &v.y);
    return v;
  }
  OfxPointI getValueAtTime(OfxTime time) const {
    OfxPointI v{};
    getValuesAtTime(time, &v.x, &v.y);
    return v;
  }
  void setValue(OfxPointI v) { setValues(v.x, v.y); }
  OfxPointI getDefault() const { return defaultStruct<OfxPointI>(); }
  void setValueAtTime(OfxTime time, OfxPointI v) { setValuesAtTime(time, v.x, v.y); }
};

class Int3DParam : public TypedParam<Int3DParam, propsets::ParamInteger3D> {
 public:
  using TypedParam::TypedParam;
  static constexpr const char* kParamType = kOfxParamTypeInteger3D;

  Ofx3DPointI getValue() const {
    Ofx3DPointI v{};
    getValues(&v.x, &v.y, &v.z);
    return v;
  }
  Ofx3DPointI getValueAtTime(OfxTime time) const {
    Ofx3DPointI v{};
    getValuesAtTime(time, &v.x, &v.y, &v.z);
    return v;
  }
  void setValue(const Ofx3DPointI& v) { setValues(v.x, v.y, v.z); }
  Ofx3DPointI getDefault() const { return defaultStruct<Ofx3DPointI>(); }
  void setValueAtTime(OfxTime time, const Ofx3DPointI& v) {
    setValuesAtTime(time, v.x, v.y, v.z);
  }
};

// Booleans travel through the suite as ints.
class BooleanParam : public TypedParam<BooleanParam, propsets::ParamBoolean> {
 public:
  using TypedParam::TypedParam;
  static constexpr const char* kParamType = kOfxParamTypeBoolean;

  bool getValue() const {
    int v = 0;
    getValues(&v);
    return v != 0;
  }
  bool getValueAtTime(OfxTime time) const {
    int v = 0;
    getValuesAtTime(time, &v);
    return v != 0;
  }
  void setValue(bool v) { setValues(v ? 1 : 0); }
  bool getDefault() const { return defaults<int, 1>()[0] != 0; }
  void setValueAtTime(OfxTime time, bool v) { setValuesAtTime(time, v ? 1 : 0); }
};

class ChoiceParam : public IntValuedParam<ChoiceParam, propsets::ParamChoice> {
 public:
  using IntValuedParam::IntValuedParam;
  static constexpr const char* kParamType = kOfxParamTypeChoice;
};

class StrChoiceParam
    : public StringValuedParam<StrChoiceParam, propsets::ParamStrChoice> {
 public:
  using StringValuedParam::StringValuedParam;
  static constexpr const char* kParamType = kOfxParamTypeStrChoice;
};

class RGBParam : public TypedParam<RGBParam, propsets::ParamRGB> {
 public:
  using TypedParam::TypedParam;
  static constexpr const char* kParamType = kOfxParamTypeRGB;

  OfxRGBColourD getValue() const {
    OfxRGBColourD v{};
    getValues(&v.r, &v.g, &v.b);
    return v;
  }
  OfxRGBColourD getValueAtTime(OfxTime time) const {
    OfxRGBColourD v{};
    getValuesAtTime(time, &v.r, &v.g, &v.b);
    return v;
  }
  void setValue(const OfxRGBColourD& v) { setValues(v.r, v.g, v.b); }
  OfxRGBColourD getDefault() const { return defaultStruct<OfxRGBColourD>(); }
  void setValueAtTime(OfxTime time, const OfxRGBColourD& v) {
    setValuesAtTime(time, v.r, v.g, v.b);
  }
  OfxRGBColourD getDerivative(OfxTime time) const {
    OfxRGBColourD v{};
    getDerivatives(time, &v.r, &v.g, &v.b);
    return v;
  }
  OfxRGBColourD getIntegral(OfxTime time1, OfxTime time2) const {
    OfxRGBColourD v{};
    getIntegrals(time1, time2, &v.r, &v.g, &v.b);
    return v;
  }
};

class RGBAParam : public TypedParam<RGBAParam, propsets::ParamRGBA> {
 public:
  using TypedParam::TypedParam;
  static constexpr const char* kParamType = kOfxParamTypeRGBA;

  OfxRGBAColourD getValue() const {
    OfxRGBAColourD v{};
    getValues(&v.r, &v.g, &v.b, &v.a);
    return v;
  }
  OfxRGBAColourD getValueAtTime(OfxTime time) const {
    OfxRGBAColourD v{};
    getValuesAtTime(time, &v.r, &v.g, &v.b, &v.a);
    return v;
  }
  void setValue(const OfxRGBAColourD& v) { setValues(v.r, v.g, v.b, v.a); }
  OfxRGBAColourD getDefault() const { return defaultStruct<OfxRGBAColourD>(); }
  void setValueAtTime(OfxTime time, const OfxRGBAColourD& v) {
    setValuesAtTime(time, v.r, v.g, v.b, v.a);
  }
  OfxRGBAColourD getDerivative(OfxTime time) const {
    OfxRGBAColourD v{};
    getDerivatives(time, &v.r, &v.g, &v.b, &v.a);
    return v;
  }
  OfxRGBAColourD getIntegral(OfxTime time1, OfxTime time2) const {
    OfxRGBAColourD v{};
    getIntegrals(time1, time2, &v.r, &v.g, &v.b, &v.a);
    return v;
  }
};

class StringParam : public StringValuedParam<StringParam, propsets::ParamString> {
 public:
  using StringValuedParam::StringValuedParam;
  static constexpr const char* kParamType = kOfxParamTypeString;
};

class CustomParam : public StringValuedParam<CustomParam, propsets::ParamCustom> {
 public:
  using StringValuedParam::StringValuedParam;
  static constexpr const char* kParamType = kOfxParamTypeCustom;
};

// Parameters with no value of their own.
class PushButtonParam : public TypedParam<PushButtonParam, propsets::ParamPushButton> {
 public:
  using TypedParam::TypedParam;
  static constexpr const char* kParamType = kOfxParamTypePushButton;
};

class GroupParam : public TypedParam<GroupParam, propsets::ParamGroup> {
 public:
  using TypedParam::TypedParam;
  static constexpr const char* kParamType = kOfxParamTypeGroup;
};

class PageParam : public TypedParam<PageParam, propsets::ParamPage> {
 public:
  using TypedParam::TypedParam;
  static constexpr const char* kParamType = kOfxParamTypePage;
};

// An effect's parameter set, which defines parameters in the describe actions
// and fetches typed parameter instances afterwards.
class ParamSet {
 public:
  // The parameter set of an effect.
  ParamSet(OfxImageEffectHandle effect, const SuiteContainer& suites)
      : ParamSet(effect, suites.get<OfxImageEffectSuiteV1>(),
                 suites.get<OfxParameterSuiteV1>(), suites.get<OfxPropertySuiteV1>()) {}
  ParamSet(OfxImageEffectHandle effect, const OfxImageEffectSuiteV1* effectSuite,
           const OfxParameterSuiteV1* paramSuite, const OfxPropertySuiteV1* propSuite)
      : ParamSet(fetchParamSet(effectSuite, effect), paramSuite, propSuite) {}

  // Wrap a parameter set handle the caller already has.
  ParamSet(OfxParamSetHandle set, const SuiteContainer& suites)
      : ParamSet(set, suites.get<OfxParameterSuiteV1>(),
                 suites.get<OfxPropertySuiteV1>()) {}
  ParamSet(OfxParamSetHandle set, const OfxParameterSuiteV1* paramSuite,
           const OfxPropertySuiteV1* propSuite)
      : paramSuite_(detail::requireParamSuite(paramSuite)), propSuite_(propSuite),
        set_(set), props_(fetchPropSet(paramSuite_, set), propSuite) {}

  OfxParamSetHandle handle() const { return set_; }
  const OfxParameterSuiteV1* suite() const { return paramSuite_; }

  // The parameter set's property set, which the specification defines to be the
  // effect instance's property set.
  PropertyAccessor& props() { return props_; }

  // Fetch a parameter instance, e.g. params.get<DoubleParam>("scale"). Fetching
  // a parameter of another type throws OfxException(kOfxStatErrValue).
  template <class P>
  P get(std::string_view name) const {
    return P(set_, name, paramSuite_, propSuite_);
  }

  // The same, or nothing if the set has no parameter of that name, which the
  // host reports with kOfxStatErrUnknown. Any other failure throws, as does a
  // parameter of another type.
  template <class P>
  std::optional<P> find(std::string_view name) const {
    OfxParamHandle param = nullptr;
    OfxPropertySetHandle props = nullptr;
    const OfxStatus status =
        paramSuite_->paramGetHandle(set_, std::string(name).c_str(), &param, &props);
    if (status == kOfxStatErrUnknown)
      return std::nullopt;
    detail::checkParamStatus(status, "paramGetHandle");
    return P(param, paramSuite_, propSuite_);
  }

  // Define a new parameter and return the typed accessor for its descriptor.
  template <class P>
  typename P::Accessor define(std::string_view name) {
    OfxPropertySetHandle propSet = nullptr;
    detail::checkParamStatus(
        paramSuite_->paramDefine(set_, P::kParamType, std::string(name).c_str(),
                                 &propSet),
        "paramDefine");
    if (names_)
      names_->emplace_back(name);
    return typename P::Accessor(propSet, propSuite_);
  }

  // From now on, add to `names` the name of each parameter defined through this
  // set or a copy of this set. A host can't list a set's parameters, so a plugin
  // that needs all their names, as for valuesChanged(), records each name as it
  // defines the parameter.
  ParamSet& rememberNames(std::vector<std::string>& names) {
    names_ = &names;
    return *this;
  }

  // Returns "name=value" for each parameter in `names` whose value at `time`
  // isn't its default, separated by spaces. The result is a compact record of
  // what an action saw, for logging. Numbers have ten significant digits,
  // multiple numbers are joined by commas, and a string containing a space, '='
  // or '"' is quoted. A parameter with no value (a group, page, push button,
  // custom or parametric parameter) is left out, and a parameter that the host
  // can't read appears as "name=?". A spatial parameter whose default is
  // normalised appears even at its default, because the default is in different
  // coordinates from the value.
  std::string valuesChanged(const std::vector<std::string>& names, OfxTime time) const {
    std::string text;
    for (const std::string& name : names) {
      std::optional<std::pair<std::string, std::string>> value;
      try {
        value = valueAndDefault(name, time);
      } catch (const std::exception&) {
        value = std::pair(std::string("?"), std::string());
      }
      if (!value || value->first == value->second)
        continue;
      if (!text.empty())
        text += ' ';
      text += name + '=' + value->first;
    }
    return text;
  }

  propsets::ParamDouble defineDouble(std::string_view name) {
    return define<DoubleParam>(name);
  }
  propsets::ParamDouble2D defineDouble2D(std::string_view name) {
    return define<Double2DParam>(name);
  }
  propsets::ParamDouble3D defineDouble3D(std::string_view name) {
    return define<Double3DParam>(name);
  }
  propsets::ParamInteger defineInt(std::string_view name) {
    return define<IntParam>(name);
  }
  propsets::ParamInteger2D defineInt2D(std::string_view name) {
    return define<Int2DParam>(name);
  }
  propsets::ParamInteger3D defineInt3D(std::string_view name) {
    return define<Int3DParam>(name);
  }
  propsets::ParamBoolean defineBoolean(std::string_view name) {
    return define<BooleanParam>(name);
  }
  propsets::ParamChoice defineChoice(std::string_view name) {
    return define<ChoiceParam>(name);
  }
  propsets::ParamStrChoice defineStrChoice(std::string_view name) {
    return define<StrChoiceParam>(name);
  }
  propsets::ParamRGB defineRGB(std::string_view name) { return define<RGBParam>(name); }
  propsets::ParamRGBA defineRGBA(std::string_view name) {
    return define<RGBAParam>(name);
  }
  propsets::ParamString defineString(std::string_view name) {
    return define<StringParam>(name);
  }
  propsets::ParamCustom defineCustom(std::string_view name) {
    return define<CustomParam>(name);
  }
  propsets::ParamPushButton definePushButton(std::string_view name) {
    return define<PushButtonParam>(name);
  }
  propsets::ParamGroup defineGroup(std::string_view name) {
    return define<GroupParam>(name);
  }
  propsets::ParamPage definePage(std::string_view name) {
    return define<PageParam>(name);
  }

  // Group parameter changes into one undo/redo block. Use either these or an
  // EditScope for an edit, not both. editEnd() cannot know that a scope holds
  // the edit, and the scope would end the edit again when it is destroyed. To
  // end a scope's edit early, reset() the scope. To see paramEditEnd's status,
  // release() the scope and then call editEnd().
  void editBegin(std::string_view label) {
    detail::checkParamStatus(
        paramSuite_->paramEditBegin(set_, std::string(label).c_str()), "paramEditBegin");
  }
  void editEnd() {
    detail::checkParamStatus(paramSuite_->paramEditEnd(set_), "paramEditEnd");
  }

  // RAII form of editBegin/editEnd, and an alternative to them. An EditScope
  // holds an edit and ends it with paramEditEnd when the EditScope is destroyed,
  // so calling editEnd() for the same edit would end it twice. An EditScope
  // holds the set's handle and suite rather than the ParamSet, so it may outlive
  // the ParamSet it came from. That is also why no ParamSet can tell that an
  // EditScope holds the set's edit. An EditScope can take over an edit that C
  // code began, and can hand the edit back with release(). The edit belongs to
  // the set and has no handle of its own, so taking over an edit is a named
  // function rather than a constructor.
  class EditScope {
   public:
    // Begin an edit with paramEditBegin.
    EditScope(OfxParamSetHandle set, const OfxParameterSuiteV1* paramSuite,
              std::string_view label)
        : paramSuite_(paramSuite), set_(set) {
      detail::checkParamStatus(
          paramSuite_->paramEditBegin(set_, std::string(label).c_str()),
          "paramEditBegin");
    }
    EditScope(const ParamSet& set, std::string_view label)
        : EditScope(set.handle(), set.suite(), label) {}

    // Take over the edit that C code began on `set` with paramEditBegin. From
    // then on the EditScope ends that edit.
    [[nodiscard]] static EditScope adoptBegun(
        OfxParamSetHandle set, const OfxParameterSuiteV1* paramSuite) noexcept {
      return EditScope(set, paramSuite);
    }

    ~EditScope() { reset(); }

    EditScope(const EditScope&) = delete;
    EditScope& operator=(const EditScope&) = delete;

    EditScope(EditScope&& other) noexcept
        : paramSuite_(other.paramSuite_), set_(std::exchange(other.set_, nullptr)) {}

    EditScope& operator=(EditScope&& other) noexcept {
      if (this != &other) {
        reset();
        paramSuite_ = other.paramSuite_;
        set_ = std::exchange(other.set_, nullptr);
      }
      return *this;
    }

    // End the edit now, leaving this EditScope empty. The destructor calls
    // reset() and cannot report a failure, so paramEditEnd's status is dropped.
    // Where the status matters, release() the edit and end it directly.
    void reset() noexcept {
      if (set_)
        static_cast<void>(paramSuite_->paramEditEnd(std::exchange(set_, nullptr)));
    }

    // Hand the edit to C code, leaving this EditScope empty. The C code must then
    // end the edit with paramEditEnd. Returns the set that the edit belongs to,
    // or null if there is no edit to end.
    [[nodiscard]] OfxParamSetHandle release() noexcept {
      return std::exchange(set_, nullptr);
    }

   private:
    EditScope(OfxParamSetHandle set, const OfxParameterSuiteV1* paramSuite) noexcept
        : paramSuite_(paramSuite), set_(set) {}

    const OfxParameterSuiteV1* paramSuite_;
    OfxParamSetHandle set_;
  };

  EditScope editScope(std::string_view label) { return EditScope(*this, label); }

 private:
  static OfxParamSetHandle fetchParamSet(const OfxImageEffectSuiteV1* effectSuite,
                                         OfxImageEffectHandle effect) {
    if (!effectSuite)
      throw SuiteNotFoundException(kOfxStatErrMissingHostFeature, kOfxImageEffectSuite);
    OfxParamSetHandle set = nullptr;
    detail::checkParamStatus(effectSuite->getParamSet(effect, &set), "getParamSet");
    return set;
  }

  static OfxPropertySetHandle fetchPropSet(const OfxParameterSuiteV1* suite,
                                           OfxParamSetHandle set) {
    OfxPropertySetHandle propSet = nullptr;
    detail::checkParamStatus(suite->paramSetGetPropertySet(set, &propSet),
                             "paramSetGetPropertySet");
    return propSet;
  }

  // Numbers in the format that valuesChanged() uses.
  template <typename T, size_t N>
  static std::string numbersText(const std::array<T, N>& values) {
    std::string text;
    for (size_t i = 0; i < N; ++i) {
      char number[32];
      std::snprintf(number, sizeof number, "%.10g", static_cast<double>(values[i]));
      if (i > 0)
        text += ',';
      text += number;
    }
    return text;
  }

  static std::string stringText(std::string_view value) {
    if (!value.empty() && value.find_first_of(" =\"") == std::string_view::npos)
      return std::string(value);
    std::string text = "\"";
    for (const char c : value) {
      if (c == '"' || c == '\\')
        text += '\\';
      text += c;
    }
    return text + '"';
  }

  // A parameter's value at `time` and its default, in the format that
  // valuesChanged() uses, or nothing for a parameter with no value.
  std::optional<std::pair<std::string, std::string>> valueAndDefault(
      std::string_view name, OfxTime time) const {
    const ParamBase param = get<ParamBase>(name);
    const std::string_view type = param.type();
    const PropertyAccessor& props = param.props();
    const auto numbers = [&](auto value) {
      decltype(value) fallback{};
      props.getRawN(kOfxParamPropDefault, static_cast<int>(fallback.size()),
                    fallback.data());
      return std::pair(numbersText(value), numbersText(fallback));
    };
    const auto ints = [&](auto... value) {
      return numbers(std::array<int, sizeof...(value)>{value...});
    };
    const auto doubles = [&](auto... value) {
      return numbers(std::array<double, sizeof...(value)>{value...});
    };
    const auto string = [&](const std::string& value) {
      return std::pair(stringText(value),
                       stringText(props.getRaw<const char*>(kOfxParamPropDefault)));
    };
    if (type == kOfxParamTypeDouble)
      return doubles(get<DoubleParam>(name).getValueAtTime(time));
    if (type == kOfxParamTypeDouble2D) {
      const OfxPointD v = get<Double2DParam>(name).getValueAtTime(time);
      return doubles(v.x, v.y);
    }
    if (type == kOfxParamTypeDouble3D) {
      const Ofx3DPointD v = get<Double3DParam>(name).getValueAtTime(time);
      return doubles(v.x, v.y, v.z);
    }
    if (type == kOfxParamTypeInteger)
      return ints(get<IntParam>(name).getValueAtTime(time));
    if (type == kOfxParamTypeInteger2D) {
      const OfxPointI v = get<Int2DParam>(name).getValueAtTime(time);
      return ints(v.x, v.y);
    }
    if (type == kOfxParamTypeInteger3D) {
      const Ofx3DPointI v = get<Int3DParam>(name).getValueAtTime(time);
      return ints(v.x, v.y, v.z);
    }
    if (type == kOfxParamTypeBoolean)
      return ints(get<BooleanParam>(name).getValueAtTime(time) ? 1 : 0);
    if (type == kOfxParamTypeChoice)
      return ints(get<ChoiceParam>(name).getValueAtTime(time));
    if (type == kOfxParamTypeRGB) {
      const OfxRGBColourD v = get<RGBParam>(name).getValueAtTime(time);
      return doubles(v.r, v.g, v.b);
    }
    if (type == kOfxParamTypeRGBA) {
      const OfxRGBAColourD v = get<RGBAParam>(name).getValueAtTime(time);
      return doubles(v.r, v.g, v.b, v.a);
    }
    if (type == kOfxParamTypeStrChoice)
      return string(get<StrChoiceParam>(name).getValueAtTime(time));
    if (type == kOfxParamTypeString)
      return string(get<StringParam>(name).getValueAtTime(time));
    return std::nullopt;
  }

  const OfxParameterSuiteV1* paramSuite_;
  const OfxPropertySuiteV1* propSuite_;
  OfxParamSetHandle set_;
  PropertyAccessor props_;
  std::vector<std::string>* names_ = nullptr;
};

// A parameter's value at `time`, or its current value if there is no time.
template <class P>
auto valueOf(const P& param, std::optional<OfxTime> time) {
  return time ? param.getValueAtTime(*time) : param.getValue();
}

// Sets a parameter's value the way a user's edit does. If the parameter has
// keys and there is a time, the value is set on a key at `time`. Otherwise the
// current value is set, so a parameter that isn't animated doesn't become
// animated.
template <class P, class V>
void setAt(P param, std::optional<OfxTime> time, const V& value) {
  if (time && param.numKeys() > 0)
    param.setValueAtTime(*time, value);
  else
    param.setValue(value);
}

// A menu of options, each with an id and a label to show. If the host accepts a
// StrChoice parameter, the menu is a StrChoice parameter, which saves the chosen
// option's id. A later version of the plugin may then add, remove or reorder
// options without changing the choices in saved projects. Otherwise the menu is
// a Choice parameter, which saves the option's position in the list. Either
// way, the menu's value is an option id. A parameter must keep its type from
// one version of a plugin to the next, so a menu that replaces a published
// Choice parameter needs a new name.
class Menu {
 public:
  struct Option {
    std::string id;
    std::string label;
  };

  // The result of define(): the parameter's properties, and whether the
  // parameter is a StrChoice parameter.
  struct Defined {
    PropertyAccessor props;
    bool strChoice;

    // The parameter's label, hint, parent and the other properties that every
    // parameter has.
    propsets::ParamCommon common() const { return propsets::ParamCommon(props); }
    // Whether the parameter animates, and the other properties that every
    // parameter with a value has.
    propsets::ParamValue value() const { return propsets::ParamValue(props); }
  };

  Menu(std::string name, std::vector<Option> options)
      : name_(std::move(name)), options_(std::move(options)) {
    if (options_.empty())
      throw OfxException(kOfxStatErrValue,
                         ::openfx::format("menu {} has no options", name_));
  }

  const std::string& name() const { return name_; }
  const std::vector<Option>& options() const { return options_; }

  // Defines the menu in `params`, with the option `defaultId` as its default, or
  // the first option if there is no such option. The menu is a StrChoice
  // parameter unless `tryStrChoice` is false or the host refuses a StrChoice
  // parameter. Some hosts accept a StrChoice parameter without setting
  // kOfxParamHostPropSupportsStrChoice, so a plugin with several menus tries to
  // define one rather than checking that property. It passes each define() the
  // previous result's strChoice, so that a host that refused once isn't asked
  // again.
  Defined define(ParamSet& params, std::string_view defaultId,
                 bool tryStrChoice = true) const {
    const std::size_t chosen = indexOf(defaultId).value_or(0);
    if (tryStrChoice) {
      std::optional<propsets::ParamStrChoice> menu;
      try {
        menu = params.defineStrChoice(name_);
      } catch (const OfxException&) {  // NOLINT(bugprone-empty-catch): no StrChoice here
      }
      if (menu) {
        for (std::size_t i = 0; i < options_.size(); ++i)
          menu->setChoiceOption(options_[i].label.c_str(), int(i))
              .setChoiceEnum(options_[i].id.c_str(), int(i));
        menu->setDefaultValue(options_[chosen].id.c_str());
        return {menu->props(), true};
      }
    }
    auto menu = params.defineChoice(name_);
    for (std::size_t i = 0; i < options_.size(); ++i)
      menu.setChoiceOption(options_[i].label.c_str(), int(i));
    menu.setDefaultValue(int(chosen));
    return {menu.props(), false};
  }

  // The id of the option chosen at `time`, or of the current choice if there is
  // no time. A Choice index outside the range of options gives the nearest
  // option.
  std::string valueOf(const ParamSet& params,
                      std::optional<OfxTime> time = std::nullopt) const {
    if (isStrChoice(params))
      return plugin::valueOf(params.get<StrChoiceParam>(name_), time);
    const int index = plugin::valueOf(params.get<ChoiceParam>(name_), time);
    return options_[std::size_t(std::clamp(index, 0, int(options_.size()) - 1))].id;
  }

  // Chooses the option `id` the way setAt() sets a value. If the menu has no
  // option with that id, this throws OfxException(kOfxStatErrValue).
  void setAt(ParamSet& params, std::optional<OfxTime> time, std::string_view id) const {
    const auto index = indexOf(id);
    if (!index)
      throw OfxException(kOfxStatErrValue,
                         ::openfx::format("menu {} has no option {}", name_, id));
    if (isStrChoice(params))
      plugin::setAt(params.get<StrChoiceParam>(name_), time, options_[*index].id);
    else
      plugin::setAt(params.get<ChoiceParam>(name_), time, int(*index));
  }

 private:
  std::optional<std::size_t> indexOf(std::string_view id) const {
    for (std::size_t i = 0; i < options_.size(); ++i)
      if (options_[i].id == id)
        return i;
    return std::nullopt;
  }
  bool isStrChoice(const ParamSet& params) const {
    return std::string_view(params.get<ParamBase>(name_).type()) ==
           kOfxParamTypeStrChoice;
  }

  std::string name_;
  std::vector<Option> options_;
};

}  // namespace openfx::plugin

OPENFX_HIDDEN_END
