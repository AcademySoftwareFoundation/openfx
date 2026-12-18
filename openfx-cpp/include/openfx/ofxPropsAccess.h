// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include <ofxCore.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <initializer_list>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "ofxCStringView.h"
#include "ofxExceptions.h"
#include "ofxMisc.h"
#include "ofxPropsMetadata.h"
#include "ofxSuites.h"

/**
 * PropertyAccessor: type-safe access to one property set through the C
 * property suite. For example:
 *
 *   using openfx::PropertyAccessor;
 *   using openfx::PropId;
 *
 *   void example(OfxPropertySetHandle handle, const OfxPropertySuiteV1* propSuite) {
 *     PropertyAccessor props(handle, propSuite);
 *
 *     // The PropId gives the property's name, type and dimension. A string is
 *     // returned as a CStringView, and == compares its content.
 *     props.set<PropId::OfxPropLabel>("Gain").set<PropId::OfxPropShortLabel>("G");
 *     openfx::CStringView label = props.get<PropId::OfxPropLabel>();
 *     bool isGain = label == "Gain";
 *     int connected = props.get<PropId::OfxImageClipPropConnected>();  // a bool
 *     OfxRectD rod = props.getRectD<PropId::OfxImageEffectPropRegionOfDefinition>();
 *     props.set<PropId::OfxImageEffectPropFrameRange>(OfxRangeD{1, 100});
 *     props.setAll<PropId::OfxPropVersion>({1, 0, 0});
 *     std::vector<int> version = props.getAll<PropId::OfxPropVersion>();
 *
 *     // For a property that has more than one type, give the type to use.
 *     double displayMax = props.get<PropId::OfxParamPropDisplayMax, double>();
 *     props.set<PropId::OfxParamPropDisplayMax, double>(10.5);
 *
 *     // An enum property's values come from the metadata.
 *     using Extraction = openfx::EnumValue<PropId::OfxImageClipPropFieldExtraction>;
 *     if (Extraction::isValid(kOfxImageFieldSingle))
 *       props.set<PropId::OfxImageClipPropFieldExtraction>(kOfxImageFieldSingle);
 *
 *     // For a property that the set may not have, or may hold no value for yet,
 *     // use soft(), find() or exists().
 *     auto space = props.soft().get<PropId::OfxImageClipPropColourspace>();  // or ""
 *     auto found = props.find<PropId::OfxImageClipPropColourspace>();  // or nullopt
 *     bool hasColourspace = props.exists<PropId::OfxImageClipPropColourspace>();
 *
 *     // Any property by name, and the suite itself.
 *     double gain = props.getRaw<double>("com.example.Gain");
 *     props.setRaw("com.example.Pass", 2);
 *     double rgb[3] = {};
 *     props.getRawN("com.example.Colour", 3, rgb);
 *     props.reset("com.example.Colour");
 *     int n = props.getDimensionRaw("com.example.Colour");
 *     props.suite()->propGetDimension(props.handle(), "com.example.Colour", &n);
 *   }
 */

namespace openfx {

// ============================================================================
// Host-Extensible Property System Support
// ============================================================================
//
// This section enables hosts to define their own custom properties in their
// own namespaces while maintaining the same type safety as standard OpenFX
// properties. This is achieved through C++17 auto template parameters and
// argument-dependent lookup (ADL).
//
// How it works:
//   1. Hosts define their own PropId enum in their namespace (e.g., myhost::PropId)
//   2. Hosts define PropTraits specializations in their namespace
//   3. Hosts define a prop_traits_helper function for ADL lookup
//   4. PropertyAccessor uses template<auto id> to accept any enum type
//   5. PropTraits_t<id> uses ADL to find the correct PropTraits in the right namespace
//
// Example host usage (in host's header file):
//   namespace myhost {
//     enum class PropId { CustomProperty, ... };
//     namespace properties {
//       template<PropId id> struct PropTraits;
//       template<> struct PropTraits<PropId::CustomProperty> { ... };
//     }
//     // Enable ADL lookup
//     template<PropId id>
//     properties::PropTraits<id> prop_traits_helper(std::integral_constant<PropId, id>);
//   }
//
// Plugin usage:
//   props.get<openfx::PropId::OfxPropLabel>();  // Standard property
//   props.get<myhost::PropId::CustomProperty>();  // Host property
//
// ============================================================================

// Forward declare the ADL helper for standard OpenFX properties.
// This function is never actually called - it's only used for type deduction via
// decltype. It must be in the same namespace as PropId (openfx) for ADL to work.
template <PropId id>
properties::PropTraits<id> prop_traits_helper(std::integral_constant<PropId, id>);

// PropTraits_t: Type alias that uses ADL to find the correct PropTraits
// for any PropId enum (openfx::PropId or host-defined).
// The decltype+ADL pattern allows each namespace to provide its own prop_traits_helper.
template <auto id>
using PropTraits_t =
    decltype(prop_traits_helper(std::integral_constant<decltype(id), id>{}));

// Type-mapping helper to infer C++ type from PropType
template <PropType propType>
struct PropTypeToNative {
  using type = void;  // Default case, should never be used directly
};

// Specializations for each property type
template <>
struct PropTypeToNative<PropType::Int> {
  using type = int;
};
template <>
struct PropTypeToNative<PropType::Double> {
  using type = double;
};
template <>
struct PropTypeToNative<PropType::Enum> {
  using type = const char*;
};
template <>
struct PropTypeToNative<PropType::Bool> {
  using type = int;
};
template <>
struct PropTypeToNative<PropType::String> {
  using type = const char*;
};
template <>
struct PropTypeToNative<PropType::Pointer> {
  using type = void*;
};

namespace detail {
// Whether a setter takes a C as a list of values: not a number, a pointer, a
// string or a struct of values, which have setters of their own.
template <typename C>
inline constexpr bool is_value_list_v =
    !std::is_arithmetic_v<C> && !std::is_pointer_v<C> &&
    !std::is_convertible_v<const C&, std::string_view> && ValueStruct<C>::size == 0;

// Whether a container can be resized, as a std::vector can and a std::array
// can't.
template <typename C, typename = void>
inline constexpr bool is_resizable_v = false;
template <typename C>
inline constexpr bool
    is_resizable_v<C, std::void_t<decltype(std::declval<C&>().resize(std::size_t{}))>> =
        true;
}  // namespace detail

// The type a typed getter returns for a property whose C type is T. A string is
// returned as a CStringView, which compares by content, and any other type as T.
template <typename T>
using PropValue_t = std::conditional_t<std::is_same_v<T, const char*>, CStringView, T>;

// Helper to access enum property values with strong typing.
// Works with any PropId enum (standard OpenFX or host-defined).
template <auto id>
struct EnumValue {
  using Traits = PropTraits_t<id>;

  // A constant index is checked when it is used in a constant expression. An index
  // known only at run time can't be checked at compile time.
  static constexpr const char* get(size_t index) { return Traits::def.enumValues[index]; }

  static constexpr size_t size() { return Traits::def.enumValues.size(); }

  static constexpr bool isValid(std::string_view value) {
    for (auto val : Traits::def.enumValues) {
      if (value == val)
        return true;
    }
    return false;
  }
};

// Type-safe property accessor for any props of a given prop set.
//
// Every call is strict. A failed suite call throws PropertyNotFoundException
// when the set doesn't have the property (kOfxStatErrUnknown), and OfxException
// with the suite's status for any other failure. The exception message gives the
// property and the status. Nothing is logged; the exception is the only report of
// a failure. This applies equally to a property that the specification lets a
// host or a plugin leave out.
//
// For a property that may be missing, or that a host may hold with no values
// until it knows them, soft() returns a copy of the accessor that forgives those
// two failures and no other. Writing or resetting a property that the set
// doesn't have does nothing. Reading either kind of property returns the
// fallback for its type, which is the same from every getter:
//
//   int, bool     0, false
//   double        0.0
//   string        "", never null: an empty CStringView, or a static empty
//                 string from getRaw<const char*>()
//   void*         nullptr
//   dimension     0, so a soft getAll() of a variable-dimension property
//                 returns no values
//
// Any other failure, such as a bad handle, an index past the values a property
// holds or a value of the wrong type, throws from a soft copy just as from a
// strict one. To tell a property with no value from a property that holds the
// fallback value, use find<id>() or findRaw<T>(), which return std::nullopt for
// a missing property or one that holds no values; exists() tells those two apart.
class PropertyAccessor {
 public:
  // Basic constructor
  explicit PropertyAccessor(OfxPropertySetHandle propset,
                            const OfxPropertySuiteV1* prop_suite)
      : propset_(propset), propSuite_(prop_suite) {
    if (!propSuite_) {
      throw SuiteNotFoundException(kOfxStatErrMissingHostFeature,
                                   "PropertyAccessor: missing property suite");
    }
  }

  // Constructor taking a prop set and a suites container, for simplicity
  explicit PropertyAccessor(OfxPropertySetHandle propset, const SuiteContainer& suites)
      : propset_(propset) {
    propSuite_ = suites.get<OfxPropertySuiteV1>();
    if (!propSuite_) {
      throw SuiteNotFoundException(kOfxStatErrMissingHostFeature,
                                   "PropertyAccessor: missing property suite");
    }
  }

  // Convenience constructors for ImageEffect -- get effect property set & construct
  // accessor. If the host doesn't return a property set, these throw OfxException
  // with the host's status, or with kOfxStatErrBadHandle if the host returned
  // kOfxStatOK without a property set.
  explicit PropertyAccessor(OfxImageEffectHandle effect,
                            const OfxImageEffectSuiteV1* effects_suite,
                            const OfxPropertySuiteV1* prop_suite)
      : propset_(nullptr), propSuite_(prop_suite) {
    if (!propSuite_) {
      throw SuiteNotFoundException(kOfxStatErrMissingHostFeature,
                                   "PropertyAccessor: missing property suite");
    }
    if (!effects_suite) {
      throw SuiteNotFoundException(kOfxStatErrMissingHostFeature,
                                   "PropertyAccessor: missing effects suite");
    }
    requirePropSet(effects_suite->getPropertySet(effect, &propset_), "getPropertySet");
  }

  explicit PropertyAccessor(OfxImageEffectHandle effect, const SuiteContainer& suites)
      : PropertyAccessor(effect, suites.get<OfxImageEffectSuiteV1>(),
                         suites.get<OfxPropertySuiteV1>()) {}

  // Convenience constructors for Interact -- get the interact's property set &
  // construct accessor. These throw in the same way as the ImageEffect constructors.
  explicit PropertyAccessor(OfxInteractHandle interact,
                            const OfxInteractSuiteV1* interact_suite,
                            const OfxPropertySuiteV1* prop_suite)
      : propset_(nullptr), propSuite_(prop_suite) {
    if (!propSuite_) {
      throw SuiteNotFoundException(kOfxStatErrMissingHostFeature,
                                   "PropertyAccessor: missing property suite");
    }
    if (!interact_suite) {
      throw SuiteNotFoundException(kOfxStatErrMissingHostFeature,
                                   "PropertyAccessor: missing interact suite");
    }
    requirePropSet(interact_suite->interactGetPropertySet(interact, &propset_),
                   "interactGetPropertySet");
  }
  explicit PropertyAccessor(OfxInteractHandle interact, const SuiteContainer& suites)
      : PropertyAccessor(interact, suites.get<OfxInteractSuiteV1>(),
                         suites.get<OfxPropertySuiteV1>()) {}

  // Get property value using PropId (compile-time type checking).
  // Works with any PropId enum (openfx::PropId or host-defined).
  // The guard is a non-type parameter, so that a call to get<id, T>() below can't
  // satisfy the guard with a type argument, which would make the two overloads
  // ambiguous.
  template <auto id, std::enable_if_t<!PropTraits_t<id>::is_multitype, int> = 0>
  PropValue_t<typename PropTraits_t<id>::type> get(int index = 0) const {
    using Traits = PropTraits_t<id>;
    return readOr<typename Traits::type>(Traits::def.name, index, soft_);
  }

  // Get multi-type property value (requires explicit type).
  // Works with any PropId enum (openfx::PropId or host-defined).
  template <auto id, typename T,
            std::enable_if_t<PropTraits_t<id>::is_multitype, int> = 0>
  T get(int index = 0) const {
    static_assert(canRead<id, T>(),
                  "Requested type is not compatible with this property");
    return readOr<T>(PropTraits_t<id>::def.name, index, soft_);
  }

  // Returns the value at index, or std::nullopt if the set doesn't have the
  // property or holds no values for it. Use this to tell a property with no value
  // from a property that holds the fallback value. Any other failure throws, as
  // with get<id>().
  template <auto id, std::enable_if_t<!PropTraits_t<id>::is_multitype, int> = 0>
  std::optional<PropValue_t<typename PropTraits_t<id>::type>> find(int index = 0) const {
    using Traits = PropTraits_t<id>;
    return read<typename Traits::type>(Traits::def.name, index, true);
  }

  // The same, for a multi-type property read as type T.
  template <auto id, typename T,
            std::enable_if_t<PropTraits_t<id>::is_multitype, int> = 0>
  std::optional<T> find(int index = 0) const {
    static_assert(canRead<id, T>(),
                  "Requested type is not compatible with this property");
    return read<T>(PropTraits_t<id>::def.name, index, true);
  }

  // Set property value using PropId (compile-time type checking).
  // Works with any PropId enum (openfx::PropId or host-defined).
  // An enum property accepts any string, as in the C API, because hosts and later
  // versions of the specification use values that the metadata doesn't list.
  // EnumValue<id>::isValid() checks a value against the list.
  template <auto id>
  PropertyAccessor& set(typename PropTraits_t<id>::type value, int index = 0) {
    using Traits = PropTraits_t<id>;
    static_assert(!Traits::is_multitype,
                  "This property supports multiple types. Use set<PropId, T>() instead.");
    write(Traits::def.name, value, index, soft_);
    return *this;
  }

  // Set multi-type property value (requires explicit type).
  // Should only be used for multitype props (SFINAE).
  // Works with any PropId enum (openfx::PropId or host-defined).
  template <auto id, typename T,
            typename = std::enable_if_t<PropTraits_t<id>::is_multitype>>
  PropertyAccessor& set(T value, int index = 0) {
    using Traits = PropTraits_t<id>;

    // Check if T is compatible with any of the supported PropTypes
    constexpr bool isValidType = [&]() {
      for (const auto& type : Traits::def.supportedTypes) {
        if constexpr (std::is_same_v<T, int> || std::is_same_v<T, bool>) {
          if (type == PropType::Int || type == PropType::Bool)
            return true;
        } else if constexpr (std::is_same_v<T, double> || std::is_same_v<T, float>) {
          if (type == PropType::Double)
            return true;
        } else if constexpr (std::is_same_v<T, const char*>) {
          if (type == PropType::String)  // no Enums here -- there shouldn't be
                                         // any multi-type enums
            return true;
        } else if constexpr (std::is_same_v<T, void*>) {
          if (type == PropType::Pointer)
            return true;
        }
      }
      return false;
    }();

    static_assert(isValidType, "Requested type is not compatible with this property");
    write(Traits::def.name, value, index, soft_);
    return *this;
  }

  // Get all values of a property (for single-type properties).
  // Works with any PropId enum (openfx::PropId or host-defined).
  template <auto id>
  auto getAll() const {
    static_assert(!PropTraits_t<id>::is_multitype,
                  "This property supports multiple types. Use getAllTyped<PropId, "
                  "ElementType>() instead.");
    assert(propset_ != nullptr);

    using ValueType = PropValue_t<typename PropTraits_t<id>::type>;

    // If dimension is known at compile time, use std::array for stack allocation
    if constexpr (PropTraits_t<id>::dimension > 0) {
      constexpr int dim = PropTraits_t<id>::dimension;
      std::array<ValueType, dim> values;
      readAll(PropTraits_t<id>::def.name, values);
      return values;
    } else {
      // Otherwise use std::vector for dynamic sizing. From soft(), a property
      // the set does not have has no values.
      std::vector<ValueType> values;
      readAll(PropTraits_t<id>::def.name, values);
      return values;
    }
  }

  // Get all values of a multi-type property - require explicit ElementType.
  // Works with any PropId enum (openfx::PropId or host-defined).
  template <auto id, typename ElementType>
  auto getAllTyped() const {
    static_assert(
        PropTraits_t<id>::is_multitype,
        "This property does not support multiple types. Use getAll<PropId>() instead.");
    assert(propset_ != nullptr);

    // If dimension is known at compile time, use std::array for stack allocation
    if constexpr (PropTraits_t<id>::dimension > 0) {
      constexpr int dim = PropTraits_t<id>::dimension;
      std::array<ElementType, dim> values;
      readAll(PropTraits_t<id>::def.name, values);
      return values;
    } else {
      // Otherwise use std::vector for dynamic sizing. From soft(), a property
      // the set does not have has no values.
      std::vector<ElementType> values;
      readAll(PropTraits_t<id>::def.name, values);
      return values;
    }
  }

  // Set all values of a prop. A property of variable dimension ends up with
  // exactly the values given. If the property held more values, it is reset
  // first, which is what shortening a choice parameter's options on an instance
  // requires.

  // For single-type properties with any container. The container for a string
  // property may hold std::string.
  // Works with any PropId enum (openfx::PropId or host-defined).
  template <auto id,
            typename Container>  // Container must have size() and operator[]
  PropertyAccessor& setAll(const Container& values) {
    static_assert(!PropTraits_t<id>::is_multitype,
                  "This property supports multiple types. Use "
                  "setAllTyped<PropId, ElementType>(container) instead.");
    assert(propset_ != nullptr);

    dropValuesPast<id>(values.size());
    for (size_t i = 0; i < values.size(); ++i) {
      this->template set<id>(cString(values[i]), static_cast<int>(i));
    }

    return *this;
  }

  // For single-type properties with initializer lists.
  // Works with any PropId enum (openfx::PropId or host-defined).
  template <auto id>
  PropertyAccessor& setAll(
      std::initializer_list<typename PropTraits_t<id>::type> values) {
    static_assert(!PropTraits_t<id>::is_multitype,
                  "This property supports multiple types. Use "
                  "setAllTyped<PropId, ElementType>() instead.");
    assert(propset_ != nullptr);

    dropValuesPast<id>(values.size());
    int index = 0;
    for (const auto& value : values) {
      this->template set<id>(value, index++);
    }

    return *this;
  }

  // A property of two, three or four numbers, read as the struct with that many
  // members of the property's type, such as OfxPointD, OfxRangeI or OfxRectD, in
  // one suite call. The struct's members take the values in order. Works with any
  // PropId enum (openfx::PropId or host-defined).
  //   OfxRangeD frames =
  //       props.getStruct<PropId::OfxImageEffectPropFrameRange, OfxRangeD>();
  template <auto id, typename Struct>
  Struct getStruct() const {
    checkStruct<id, Struct>();
    return detail::toStruct<Struct>(getAll<id>());
  }

  // Sets all the values of such a property from a struct.
  template <auto id, typename Struct,
            std::enable_if_t<detail::ValueStruct<Struct>::size != 0, int> = 0>
  PropertyAccessor& set(const Struct& value) {
    checkStruct<id, Struct>();
    return setAll<id>(detail::toArray(value));
  }

  // getStruct() for the most common structs.
  template <auto id>
  OfxPointD getPointD() const {
    return getStruct<id, OfxPointD>();
  }
  template <auto id>
  OfxPointI getPointI() const {
    return getStruct<id, OfxPointI>();
  }
  template <auto id>
  OfxRectD getRectD() const {
    return getStruct<id, OfxRectD>();
  }
  template <auto id>
  OfxRectI getRectI() const {
    return getStruct<id, OfxRectI>();
  }

  // For multi-type properties - require explicit ElementType.
  // Works with any PropId enum (openfx::PropId or host-defined).
  template <auto id, typename ElementType>
  PropertyAccessor& setAllTyped(const std::initializer_list<ElementType>& values) {
    static_assert(PropTraits_t<id>::is_multitype,
                  "This property does not support multiple types. Use "
                  "setAll<PropId>() instead.");
    assert(propset_ != nullptr);

    dropValuesPast<id>(values.size());
    int index = 0;
    for (const auto& value : values) {
      this->template set<id, ElementType>(value, index++);
    }

    return *this;
  }

  // Overload for any container with multi-type properties.
  // Works with any PropId enum (openfx::PropId or host-defined).
  template <auto id, typename ElementType, typename Container>
  PropertyAccessor& setAllTyped(const Container& values) {
    static_assert(PropTraits_t<id>::is_multitype,
                  "This property does not support multiple types. Use "
                  "setAll<PropId>() instead.");
    assert(propset_ != nullptr);

    dropValuesPast<id>(values.size());
    for (size_t i = 0; i < values.size(); ++i) {
      this->template set<id, ElementType>(cString(values[i]), static_cast<int>(i));
    }

    return *this;
  }

  // Get dimension of a property.
  // Works with any PropId enum (openfx::PropId or host-defined).
  template <auto id>
  int getDimension() const {
    using Traits = PropTraits_t<id>;
    // If dimension is known at compile time, we can just return it
    if constexpr (Traits::dimension > 0)
      return Traits::dimension;
    else
      return getDimensionRaw(Traits::def.name);
  }

  // --- Raw access: any property by name, and the suite itself -------------

  // "Escape hatch" for unchecked property access - get any property by name
  // as int, bool, double, const char* or void*
  template <typename T>
  T getRaw(const char* name, int index = 0) const {
    return readOr<T>(name, index, soft_);
  }

  // The same, but returns std::nullopt if the set doesn't have the property or
  // holds no values for it. Any other failure throws.
  template <typename T>
  std::optional<T> findRaw(const char* name, int index = 0) const {
    return read<T>(name, index, true);
  }

  // "Escape hatch" for unchecked property access - set any property by name.
  // An integral value, including bool, is set as an int, a floating-point value as
  // a double, a C string, CStringView or std::string as a string, and any other
  // pointer as a pointer.
  template <typename T>
  PropertyAccessor& setRaw(const char* name, const T& value, int index = 0) {
    write(name, value, index, soft_);
    return *this;
  }

  // Wraps the propGet*N calls, which read the first count values at once into
  // values. The values array must have room for count values. T is int, double,
  // const char* or void*. From soft(), a property that the set doesn't have, or
  // holds no values for, fills values with the fallback.
  template <typename T>
  void getRawN(const char* name, int count, T* values) const {
    assert(propset_ != nullptr);
    OfxStatus status = kOfxStatOK;
    if constexpr (std::is_same_v<T, int>)
      status = propSuite_->propGetIntN(propset_, name, count, values);
    else if constexpr (std::is_same_v<T, double>)
      status = propSuite_->propGetDoubleN(propset_, name, count, values);
    else if constexpr (std::is_same_v<T, const char*>)
      status =
          propSuite_->propGetStringN(propset_, name, count, const_cast<char**>(values));
    else if constexpr (std::is_same_v<T, void*>)
      status = propSuite_->propGetPointerN(propset_, name, count, values);
    else
      static_assert(always_false<T>::value, "Unsupported property value type");
    if (!checkRead(status, name, soft_))
      std::fill_n(values, count, fallback<T>());
  }

  // Wraps the propSet*N calls, which set count values at once, starting at
  // index 0. T is int, double, const char* or void*.
  template <typename T>
  PropertyAccessor& setRawN(const char* name, int count, const T* values) {
    assert(propset_ != nullptr);
    OfxStatus status = kOfxStatOK;
    if constexpr (std::is_same_v<T, int>)
      status = propSuite_->propSetIntN(propset_, name, count, values);
    else if constexpr (std::is_same_v<T, double>)
      status = propSuite_->propSetDoubleN(propset_, name, count, values);
    else if constexpr (std::is_same_v<T, const char*>)
      status = propSuite_->propSetStringN(propset_, name, count, values);
    else if constexpr (std::is_same_v<T, void*>)
      status = propSuite_->propSetPointerN(propset_, name, count, values);
    else
      static_assert(always_false<T>::value, "Unsupported property value type");
    check(status, name, soft_);
    return *this;
  }

  // setAll() for a property given by name. Sets the values, as setRaw() takes
  // them, starting at index 0, and drops any extra values the property had.
  template <typename Container>
  PropertyAccessor& setAllRaw(const char* name, const Container& values) {
    dropValuesPast(name, std::size(values));
    int index = 0;
    for (const auto& value : values) setRaw(name, value, index++);
    return *this;
  }
  template <typename T>
  PropertyAccessor& setAllRaw(const char* name, std::initializer_list<T> values) {
    return setAllRaw<std::initializer_list<T>>(name, values);
  }

  // Get raw dimension of a property
  int getDimensionRaw(const char* name) const {
    assert(propset_ != nullptr);
    int dimension = 0;
    return check(propSuite_->propGetDimension(propset_, name, &dimension), name, soft_)
               ? dimension
               : fallback<int>();
  }

  // Wraps the propReset call, which resets the property to its default.
  PropertyAccessor& reset(const char* name) {
    assert(propset_ != nullptr);
    check(propSuite_->propReset(propset_, name), name, soft_);
    return *this;
  }

  template <auto id>
  PropertyAccessor& reset() {
    return reset(PropTraits_t<id>::def.name);
  }

  // Whether this property set has the property, as reported by the suite at run
  // time. Any failure other than a missing property throws, as with soft(). Not to
  // be confused with prop::exists<id>() below, which is a compile-time constant.
  bool exists(const char* name) const {
    assert(propset_ != nullptr);
    int dimension = 0;
    return check(propSuite_->propGetDimension(propset_, name, &dimension), name, true);
  }

  template <auto id>
  bool exists() const {
    return exists(PropTraits_t<id>::def.name);
  }

  // A copy of this accessor that forgives a missing property (kOfxStatErrUnknown),
  // for use with a property that may not exist. A getter returns the fallback for
  // its type, as it does for a property that holds no values, and a setter or
  // reset does nothing. Any other failure still throws.
  // Calls chain as usual: props.soft().set<A>(a).set<B>(b).
  [[nodiscard]] PropertyAccessor soft() const {
    PropertyAccessor copy(*this);
    copy.soft_ = true;
    return copy;
  }

  // The property set this accessor reads and writes.
  OfxPropertySetHandle handle() const { return propset_; }

  // The property suite this accessor calls, for any suite call the accessor
  // doesn't wrap.
  const OfxPropertySuiteV1* suite() const { return propSuite_; }

 private:
  // For the constructors that get the property set from the host. A failure throws
  // with the host's status, and kOfxStatOK without a property set counts as a bad
  // handle.
  void requirePropSet(OfxStatus status, const char* call) const {
    if (status == kOfxStatOK && !propset_)
      status = kOfxStatErrBadHandle;
    if (status != kOfxStatOK)
      throw OfxException(status, call);
  }

  // For the setAll family. A variable-dimension property that holds more values
  // than are about to be set is reset first, which drops all of its values. A
  // property that the set doesn't have holds no values, and the set calls that
  // follow report the missing property.
  template <auto id>
  void dropValuesPast(size_t count) {
    if constexpr (PropTraits_t<id>::dimension == 0)
      dropValuesPast(PropTraits_t<id>::def.name, count);
  }
  void dropValuesPast(const char* name, size_t count) {
    if (static_cast<size_t>(soft().getDimensionRaw(name)) > count)
      reset(name);
  }

  // A container element converted to what set() takes: a std::string becomes its
  // C string.
  template <typename T>
  static decltype(auto) cString(const T& value) {
    if constexpr (std::is_same_v<T, std::string>)
      return value.c_str();
    else
      return (value);
  }

  // The value a soft copy reads for a property that the set doesn't have. The
  // table above the class lists these values.
  template <typename T>
  static T fallback() {
    if constexpr (std::is_same_v<T, const char*>)
      return "";
    else
      return T{};
  }

  // True if a suite call succeeded, and false if the set doesn't have the property
  // and forgiveMissing is true. Otherwise it throws PropertyNotFoundException for
  // a missing property, and OfxException for any other failure. The message gives
  // the property and the status, and for a string write, the value too.
  static bool check(OfxStatus status, const char* name, bool forgiveMissing,
                    const char* value = nullptr) {
    if (status == kOfxStatOK)
      return true;
    if (status == kOfxStatErrUnknown && forgiveMissing)
      return false;
    std::string what = name ? name : "(null)";
    if (value)
      what.append("=").append(value);
    if (status == kOfxStatErrUnknown)
      throw PropertyNotFoundException(status, what);
    throw OfxException(status, what);
  }

  // check() for a read, which also returns false if the read failed because the
  // set holds no values for the property and forgiveMissing is true.
  bool checkRead(OfxStatus status, const char* name, bool forgiveMissing) const {
    if (status == kOfxStatErrBadIndex && forgiveMissing && holdsNoValues(name))
      return false;
    return check(status, name, forgiveMissing);
  }

  bool holdsNoValues(const char* name) const {
    int dimension = 0;
    return propSuite_->propGetDimension(propset_, name, &dimension) == kOfxStatOK &&
           dimension == 0;
  }

  // Fails to compile unless the values of the property make a Struct.
  template <auto id, typename Struct>
  static constexpr void checkStruct() {
    using Traits = PropTraits_t<id>;
    static_assert(!Traits::is_multitype, "A struct needs a property of one type");
    static_assert(Traits::dimension == detail::ValueStruct<Struct>::size,
                  "The struct has a member for each of the property's values");
    static_assert(
        std::is_same_v<typename Traits::type, typename detail::ValueStruct<Struct>::type>,
        "The struct's members have the property's type");
  }

  // Whether get<id, T>() can read a property of this id as a T.
  template <auto id, typename T>
  static constexpr bool canRead() {
    for (const auto& type : PropTraits_t<id>::def.supportedTypes) {
      if constexpr (std::is_same_v<T, int> || std::is_same_v<T, bool>) {
        if (type == PropType::Int || type == PropType::Bool || type == PropType::Enum)
          return true;
      } else if constexpr (std::is_same_v<T, double>) {
        if (type == PropType::Double)
          return true;
      } else if constexpr (std::is_same_v<T, const char*>) {
        if (type == PropType::String || type == PropType::Enum)
          return true;
      } else if constexpr (std::is_same_v<T, void*>) {
        if (type == PropType::Pointer)
          return true;
      }
    }
    return false;
  }

  // Reads one value through the propGet call for its type, reading a bool as an
  // int. Returns std::nullopt if the set doesn't have the property, or holds no
  // values for it, and forgiveMissing is true. Any other failure throws.
  template <typename T>
  std::optional<T> read(const char* name, int index, bool forgiveMissing) const {
    assert(propset_ != nullptr);
    if constexpr (std::is_same_v<T, int> || std::is_same_v<T, bool>) {
      int value = 0;
      if (checkRead(propSuite_->propGetInt(propset_, name, index, &value), name,
                    forgiveMissing))
        return static_cast<T>(value);
    } else if constexpr (std::is_same_v<T, double>) {
      double value = 0;
      if (checkRead(propSuite_->propGetDouble(propset_, name, index, &value), name,
                    forgiveMissing))
        return value;
    } else if constexpr (std::is_same_v<T, const char*>) {
      char* value = nullptr;
      if (checkRead(propSuite_->propGetString(propset_, name, index, &value), name,
                    forgiveMissing))
        return value;
    } else if constexpr (std::is_same_v<T, void*>) {
      void* value = nullptr;
      if (checkRead(propSuite_->propGetPointer(propset_, name, index, &value), name,
                    forgiveMissing))
        return value;
    } else {
      static_assert(always_false<T>::value, "Unsupported property value type");
    }
    return std::nullopt;
  }

  // Fills values with all the values of a property, in one propGet*N call,
  // each value converted as read() converts it. A container that can be
  // resized, such as a std::vector, is resized to the property's dimension. A
  // container of fixed size, such as a std::array, must have room for exactly
  // the property's values, or this throws OfxException with
  // kOfxStatErrBadIndex. From soft(), a property that the set doesn't have,
  // or holds no values for, leaves a resizable container empty and fills a
  // fixed one with the fallback. One call keeps the strings valid together:
  // under a next-call string lifetime, each further call would end the strings
  // that the calls before it returned.
  template <typename Container>
  void readAll(const char* name, Container& values) const {
    assert(propset_ != nullptr);
    using T = typename Container::value_type;
    using C = std::remove_const_t<decltype(cValue(std::declval<T>()))>;
    int dimension = 0;
    const bool found =
        check(propSuite_->propGetDimension(propset_, name, &dimension), name, soft_);
    if constexpr (detail::is_resizable_v<Container>) {
      values.resize(found ? static_cast<std::size_t>(dimension) : 0);
    } else if (!found || (soft_ && dimension == 0)) {
      std::fill(values.begin(), values.end(), T(fallback<C>()));
      return;
    } else if (static_cast<std::size_t>(dimension) != values.size()) {
      throw OfxException(kOfxStatErrBadIndex,
                         std::string(name) + " has " + std::to_string(dimension) +
                             " values, where " + std::to_string(values.size()) +
                             " are expected");
    }
    if (values.empty())
      return;
    std::vector<C> raw(values.size());
    getRawN(name, static_cast<int>(raw.size()), raw.data());
    std::transform(raw.begin(), raw.end(), values.begin(),
                   [](C value) { return T(value); });
  }

  // The same, but returns the fallback for a property that the set doesn't have.
  template <typename T>
  T readOr(const char* name, int index, bool forgiveMissing) const {
    return read<T>(name, index, forgiveMissing).value_or(fallback<T>());
  }

  // A value converted to the type the C API takes: an integral type, including
  // bool, to int, a floating-point type to double, a string to const char*, and
  // any other pointer to void*.
  template <typename T>
  static auto cValue(const T& value) {
    using V = std::decay_t<T>;
    if constexpr (std::is_same_v<V, std::string> || std::is_same_v<V, CStringView>)
      return value.c_str();
    else if constexpr (std::is_same_v<V, const char*> || std::is_same_v<V, char*>)
      return static_cast<const char*>(value);
    else if constexpr (std::is_integral_v<V>)
      return static_cast<int>(value);
    else if constexpr (std::is_floating_point_v<V>)
      return static_cast<double>(value);
    else if constexpr (std::is_convertible_v<V, void*>)
      return static_cast<void*>(value);
    else
      static_assert(always_false<T>::value,
                    "A property value is a number, a string or a pointer");
  }

  // Writes one value, through the propSet call for its C type.
  template <typename T>
  void write(const char* name, const T& value, int index, bool forgiveMissing) {
    assert(propset_ != nullptr);
    const auto c = cValue(value);
    using C = std::remove_const_t<decltype(c)>;
    if constexpr (std::is_same_v<C, int>)
      check(propSuite_->propSetInt(propset_, name, index, c), name, forgiveMissing);
    else if constexpr (std::is_same_v<C, double>)
      check(propSuite_->propSetDouble(propset_, name, index, c), name, forgiveMissing);
    else if constexpr (std::is_same_v<C, const char*>)
      check(propSuite_->propSetString(propset_, name, index, c), name, forgiveMissing, c);
    else
      check(propSuite_->propSetPointer(propset_, name, index, c), name, forgiveMissing);
  }

  OfxPropertySetHandle propset_;
  const OfxPropertySuiteV1* propSuite_;
  bool soft_ = false;  // see soft()

  // Helper for static_assert to fail compilation for unsupported types
  template <typename>
  struct always_false : std::false_type {};
};

// Compile-time questions about a PropId.
namespace prop {

namespace detail {
template <auto id, typename = void>
struct HasPropTraits : std::false_type {};
template <auto id>
struct HasPropTraits<id, std::void_t<decltype(PropTraits_t<id>::def)>> : std::true_type {
};
}  // namespace detail

// Whether id is a property that the metadata declares: an openfx::PropId, or a
// host-defined PropId whose namespace provides prop_traits_helper. False for any
// other value, so generic code can test it in if constexpr or enable_if. This
// says nothing about whether a property set has the property; to find that out
// at run time, use PropertyAccessor::exists().
template <auto id>
constexpr bool exists() {
  return detail::HasPropTraits<id>::value;
}

// Helper to check if a property supports a specific C++ type.
// Works with any PropId enum (openfx::PropId or host-defined).
template <auto id, typename T>
constexpr bool supportsType() {
  constexpr auto supportedTypes = PropTraits_t<id>::def.supportedTypes;

  for (const auto& type : supportedTypes) {
    if constexpr (std::is_same_v<T, int>) {
      if (type == PropType::Int || type == PropType::Bool || type == PropType::Enum)
        return true;
    } else if constexpr (std::is_same_v<T, double>) {
      if (type == PropType::Double)
        return true;
    } else if constexpr (std::is_same_v<T, const char*>) {
      if (type == PropType::String || type == PropType::Enum)
        return true;
    } else if constexpr (std::is_same_v<T, void*>) {
      if (type == PropType::Pointer)
        return true;
    }
  }
  return false;
}
}  // namespace prop

}  // namespace openfx
