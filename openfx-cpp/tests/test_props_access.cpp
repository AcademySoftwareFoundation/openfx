// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

// openfx::PropertyAccessor, over a host property set standing in for the
// property set a host would hand to a plugin.

#include <ofxCore.h>
#include <ofxImageEffect.h>
#include <ofxInteract.h>
#include <ofxParam.h>
#include <openfx/host/ofxPropSetAccessors.h>
#include <openfx/host/ofxPropertySet.h>
#include <openfx/ofxExceptions.h>
#include <openfx/ofxMisc.h>
#include <openfx/ofxPropsAccess.h>
#include <openfx/ofxSuites.h>
#include <openfx/plugin/ofxPropSetAccessors.h>

#include <array>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "harness.h"
#include "log_capture.h"

using openfx::PropertyAccessor;
using openfx::PropId;
using openfx::host::PropertySet;

namespace {

// An accessor over a property set of the named kind, kept alive together.
struct Props {
  explicit Props(const char* setName) : set(setName) {}
  PropertySet set;
  PropertyAccessor accessor{set.handle(), PropertySet::suite()};
};

const char* kMissing = "OrgExampleHostPropNeverWritten";

// An interact suite that hands out a real property set, so an accessor built
// over an interact fails only when a suite is missing.
OfxStatus stubInteractGetPropertySet(OfxInteractHandle, OfxPropertySetHandle* out) {
  static PropertySet interact("InteractInstance");
  *out = interact.handle();
  return kOfxStatOK;
}

const OfxInteractSuiteV1* stubInteractSuite() {
  static const OfxInteractSuiteV1 suite = {nullptr, nullptr, stubInteractGetPropertySet};
  return &suite;
}

// A property suite whose every call returns one status and does nothing else.
// It returns no value and writes no log of its own, which a C host's suite
// need not do either.
OfxStatus stubStatus = kOfxStatOK;

template <typename... Args>
OfxStatus answerStubStatus(Args...) {
  return stubStatus;
}

// An accessor over that suite, returning this status. Its property set
// handle is never dereferenced.
PropertyAccessor stubAccessor(OfxStatus status) {
  static const OfxPropertySuiteV1 suite = {
      answerStubStatus, answerStubStatus, answerStubStatus, answerStubStatus,
      answerStubStatus, answerStubStatus, answerStubStatus, answerStubStatus,
      answerStubStatus, answerStubStatus, answerStubStatus, answerStubStatus,
      answerStubStatus, answerStubStatus, answerStubStatus, answerStubStatus,
      answerStubStatus, answerStubStatus};
  static int set = 0;
  stubStatus = status;
  return PropertyAccessor(reinterpret_cast<OfxPropertySetHandle>(&set), &suite);
}

// The status of the OfxException that f throws, or kOfxStatOK if f throws none.
template <class F>
OfxStatus thrownStatus(F&& f) {
  try {
    std::forward<F>(f)();
  } catch (const openfx::OfxException& e) {
    return e.code();
  }
  return kOfxStatOK;
}

}  // namespace

TEST_CASE(accessor_gets_and_sets_one_value_of_each_type) {
  Props props("ParamDouble");
  PropertyAccessor& a = props.accessor;
  int owned = 0;

  a.set<PropId::OfxPropName>("gain");
  a.set<PropId::OfxParamPropDigits>(4);
  a.set<PropId::OfxParamPropIncrement>(0.25);
  a.set<PropId::OfxParamPropSecret>(true);
  a.set<PropId::OfxParamPropDataPtr>(&owned);

  CHECK(std::string(a.get<PropId::OfxPropName>()) == "gain");
  CHECK(a.get<PropId::OfxParamPropDigits>() == 4);
  CHECK(a.get<PropId::OfxParamPropIncrement>() == 0.25);
  CHECK(a.get<PropId::OfxParamPropSecret>() == 1);
  CHECK(a.get<PropId::OfxParamPropDataPtr>() == &owned);
}

TEST_CASE(accessor_sets_one_index_of_a_multi_dimensional_property) {
  Props props("ParamDouble");
  props.accessor.set<PropId::OfxParamPropInteractMinimumSize>(3.0, 0)
      .set<PropId::OfxParamPropInteractMinimumSize>(4.0, 1);
  CHECK(props.accessor.get<PropId::OfxParamPropInteractMinimumSize>(0) == 3.0);
  CHECK(props.accessor.get<PropId::OfxParamPropInteractMinimumSize>(1) == 4.0);
}

TEST_CASE(accessor_gets_and_sets_a_multi_type_property) {
  Props props("ParamDouble");
  PropertyAccessor& a = props.accessor;
  // The first write fixes the type that the host stores the property as.
  a.set<PropId::OfxParamPropDefault, double>(0.75);
  CHECK(a.get<PropId::OfxParamPropDefault, double>() == 0.75);
  CHECK(a.get<PropId::OfxParamPropDefault, int>() == 0);  // the same value as an int

  Props ints("ParamInteger");
  ints.accessor.set<PropId::OfxParamPropDefault, int>(3);
  CHECK(ints.accessor.get<PropId::OfxParamPropDefault, int>() == 3);
  CHECK(ints.accessor.get<PropId::OfxParamPropDefault, double>() == 3.0);

  Props strings("ParamString");
  strings.accessor.set<PropId::OfxParamPropDefault, const char*>("text");
  CHECK(std::string(strings.accessor.get<PropId::OfxParamPropDefault, const char*>()) ==
        "text");
}

TEST_CASE(accessor_gets_all_values_of_a_fixed_dimension_property) {
  Props props("Image");
  props.accessor.set<PropId::OfxImageEffectPropRenderScale>(0.5, 0)
      .set<PropId::OfxImageEffectPropRenderScale>(0.25, 1);
  const std::array<double, 2> scale =
      props.accessor.getAll<PropId::OfxImageEffectPropRenderScale>();
  CHECK(scale.size() == 2);
  CHECK(scale[0] == 0.5);
  CHECK(scale[1] == 0.25);
}

TEST_CASE(accessor_gets_all_values_of_a_variable_dimension_property) {
  Props props("EffectDescriptor");
  props.accessor.setAll<PropId::OfxImageEffectPropSupportedContexts>(
      {kOfxImageEffectContextFilter, kOfxImageEffectContextGeneral});
  const std::vector<openfx::CStringView> contexts =
      props.accessor.getAll<PropId::OfxImageEffectPropSupportedContexts>();
  CHECK(contexts.size() == 2);
  CHECK(contexts[0] == kOfxImageEffectContextFilter);
  CHECK(contexts[1] == kOfxImageEffectContextGeneral);
}

TEST_CASE(accessor_gets_all_of_a_missing_variable_dimension_property_softly) {
  Props props("Image");  // declares neither of the properties read below
  const std::vector<openfx::CStringView> colourspaces =
      props.accessor.soft().getAll<PropId::OfxImageClipPropPreferredColourspaces>();
  CHECK(colourspaces.empty());
  const std::vector<double> defaults =
      props.accessor.soft().getAllTyped<PropId::OfxParamPropDefault, double>();
  CHECK(defaults.empty());
  // Read without soft(), the same properties are an error.
  CHECK_THROWS_AS(props.accessor.getAll<PropId::OfxImageClipPropPreferredColourspaces>(),
                  openfx::PropertyNotFoundException);
  CHECK_THROWS_AS((props.accessor.getAllTyped<PropId::OfxParamPropDefault, double>()),
                  openfx::PropertyNotFoundException);
}

// A vector takes as many values as the property has.
TEST_CASE(accessor_gets_all_values_into_a_vector_of_the_propertys_dimension) {
  Props props("ParamDouble3D");
  props.accessor.setAll<PropId::OfxParamPropDimensionLabel>({"x", "y", "z"});
  const auto labels = props.accessor.getAll<PropId::OfxParamPropDimensionLabel>();
  CHECK(labels.size() == 3);
  CHECK(labels.at(2) == "z");
}

// A fixed-dimension property is read into an array of its dimension. If the property
// has more or fewer values than that, the read throws. A soft copy doesn't throw if
// the property is missing or has no values.
TEST_CASE(accessor_refuses_a_fixed_dimension_property_with_another_number_of_values) {
  for (const int dimension : {1, 3}) {
    Props props("ClipDescriptor");  // has no render scale of its own
    props.set.define(kOfxImageEffectPropRenderScale, PropertySet::Type::Double,
                     dimension);
    for (const PropertyAccessor& accessor : {props.accessor, props.accessor.soft()}) {
      try {
        (void)accessor.getAll<PropId::OfxImageEffectPropRenderScale>();
        CHECK(false);
      } catch (const openfx::OfxException& e) {
        CHECK(e.code() == kOfxStatErrBadIndex);
        CHECK(std::string(e.what()).find(kOfxImageEffectPropRenderScale) !=
              std::string::npos);
      }
      CHECK_THROWS_AS(accessor.getPointD<PropId::OfxImageEffectPropRenderScale>(),
                      openfx::OfxException);
    }
  }
  Props props("ClipDescriptor");
  const OfxPointD missing =
      props.accessor.soft().getPointD<PropId::OfxImageEffectPropRenderScale>();
  CHECK(missing.x == 0.0 && missing.y == 0.0);
}

TEST_CASE(accessor_sets_all_values_from_a_container) {
  Props props("Image");
  const std::array<int, 4> bounds{1, 2, 3, 4};
  props.accessor.setAll<PropId::OfxImagePropBounds>(bounds);
  CHECK(props.accessor.get<PropId::OfxImagePropBounds>(2) == 3);
  const std::vector<double> scale{0.5, 0.5};
  props.accessor.setAll<PropId::OfxImageEffectPropRenderScale>(scale);
  CHECK(props.accessor.get<PropId::OfxImageEffectPropRenderScale>(1) == 0.5);
}

TEST_CASE(accessor_sets_all_values_of_a_variable_dimension_property_in_place_of_more) {
  Props props("ParamChoice");
  const std::vector<std::string> three{"one", "two", "three"};
  props.accessor.setAll<PropId::OfxParamPropChoiceOption>(three);
  CHECK(props.accessor.getDimension<PropId::OfxParamPropChoiceOption>() == 3);
  props.accessor.setAll<PropId::OfxParamPropChoiceOption>({"four", "five"});
  const std::vector<openfx::CStringView> options =
      props.accessor.getAll<PropId::OfxParamPropChoiceOption>();
  CHECK(options.size() == 2);
  CHECK(options[0] == "four");
  CHECK(options[1] == "five");
}

TEST_CASE(accessor_sets_all_values_of_a_property_by_name_in_place_of_more) {
  Props props("ParamChoice");
  const std::vector<std::string> three{"one", "two", "three"};
  props.accessor.setAllRaw(kOfxParamPropChoiceOption, three);
  CHECK(props.accessor.getDimensionRaw(kOfxParamPropChoiceOption) == 3);
  props.accessor.setAllRaw(kOfxParamPropChoiceOption, {"four", "five"});
  CHECK(props.accessor.getDimensionRaw(kOfxParamPropChoiceOption) == 2);
  CHECK(std::string_view(
            props.accessor.getRaw<const char*>(kOfxParamPropChoiceOption, 1)) == "five");
  // A soft copy sets nothing on a property that the set lacks, and reports nothing.
  props.accessor.soft().setAllRaw("com.example.Missing", {1.0, 2.0});
  CHECK(!props.accessor.exists("com.example.Missing"));
}

TEST_CASE(accessor_gets_and_sets_all_values_of_a_multi_type_property) {
  Props props("ParamDouble2D");
  props.accessor.setAllTyped<PropId::OfxParamPropDefault, double>({1.5, 2.5});
  const std::vector<double> defaults =
      props.accessor.getAllTyped<PropId::OfxParamPropDefault, double>();
  CHECK(defaults.size() == 2);
  CHECK(defaults[1] == 2.5);

  const std::vector<double> minima{-1.0, -2.0};
  props.accessor.setAllTyped<PropId::OfxParamPropMin, double>(minima);
  CHECK(props.accessor.get<PropId::OfxParamPropMin, double>(1) == -2.0);
}

TEST_CASE(accessor_sets_and_gets_a_rect_of_ints) {
  Props props("Image");
  props.accessor.set<PropId::OfxImagePropBounds>(OfxRectI{1, 2, 3, 4});
  const OfxRectI bounds = props.accessor.getRectI<PropId::OfxImagePropBounds>();
  CHECK(bounds.x1 == 1);
  CHECK(bounds.y1 == 2);
  CHECK(bounds.x2 == 3);
  CHECK(bounds.y2 == 4);
}

TEST_CASE(accessor_sets_and_gets_a_rect_of_doubles) {
  PropertySet set =
      PropertySet::forAction(kOfxImageEffectActionGetRegionOfDefinition, "outArgs");
  PropertyAccessor accessor(set.handle(), PropertySet::suite());
  accessor.set<PropId::OfxImageEffectPropRegionOfDefinition>(
      OfxRectD{-1.0, -2.0, 3.0, 4.0});
  const OfxRectD rod = accessor.getRectD<PropId::OfxImageEffectPropRegionOfDefinition>();
  CHECK(rod.x1 == -1.0);
  CHECK(rod.y2 == 4.0);
}

TEST_CASE(accessor_sets_and_gets_a_point) {
  Props image("Image");
  image.accessor.set<PropId::OfxImageEffectPropRenderScale>(OfxPointD{0.5, 0.25});
  const OfxPointD scale =
      image.accessor.getPointD<PropId::OfxImageEffectPropRenderScale>();
  CHECK(scale.x == 0.5);
  CHECK(scale.y == 0.25);

  Props param("ParamDouble");
  param.accessor.set<PropId::OfxParamPropInteractPreferedSize>(OfxPointI{20, 30});
  const OfxPointI size =
      param.accessor.getPointI<PropId::OfxParamPropInteractPreferedSize>();
  CHECK(size.x == 20);
  CHECK(size.y == 30);
}

TEST_CASE(accessor_sets_and_gets_a_range) {
  Props clip("ClipInstance");
  clip.accessor.set<PropId::OfxImageEffectPropFrameRange>(OfxRangeD{1, 100});
  const auto frames =
      clip.accessor.getStruct<PropId::OfxImageEffectPropFrameRange, OfxRangeD>();
  CHECK(frames.min == 1);
  CHECK(frames.max == 100);
  CHECK(clip.accessor.get<PropId::OfxImageEffectPropFrameRange>(1) == 100);
}

TEST_CASE(generated_accessors_read_and_write_points_ranges_and_colours) {
  Props clip("ClipInstance");
  openfx::host::propsets::ClipInstance(clip.accessor)
      .setFrameRange({10, 20})
      .setUnmappedFrameRange(OfxRangeD{0, 30});
  const openfx::plugin::propsets::ClipInstance instance(clip.accessor);
  const OfxRangeD frames = instance.frameRange();
  CHECK(frames.min == 10);
  CHECK(frames.max == 20);
  CHECK(instance.unmappedFrameRange().max == 30);

  Props interact("InteractInstance");
  openfx::host::propsets::InteractInstance(interact.accessor)
      .setPixelScale({0.5, 2})
      .setBackgroundColour({0.1, 0.2, 0.3});
  const openfx::plugin::propsets::InteractInstance view(interact.accessor);
  const OfxPointD scale = view.pixelScale();
  CHECK(scale.x == 0.5);
  CHECK(scale.y == 2);
  const OfxRGBColourD background = view.backgroundColour();
  CHECK(background.r == 0.1);
  CHECK(background.b == 0.3);
}

TEST_CASE(an_opengl_texture_gives_its_depth_and_components_as_enums) {
  Props texture("OpenGLTexture");
  openfx::host::propsets::OpenGLTexture(texture.accessor)
      .setPixelDepth(kOfxBitDepthHalf)
      .setComponents(kOfxImageComponentRGBA);
  const openfx::plugin::propsets::OpenGLTexture view(texture.accessor);
  CHECK(view.depthEnum() == openfx::PixelDepth::Half);
  CHECK(view.componentsEnum() == openfx::PixelComponents::RGBA);
  openfx::host::propsets::OpenGLTexture(texture.accessor)
      .setComponents("MyHostComponents");
  CHECK(!view.componentsEnum().has_value());
}

TEST_CASE(a_list_of_enum_values_reads_as_the_enumerators_it_covers) {
  Props desc("EffectDescriptor");
  openfx::plugin::propsets::EffectDescriptor(desc.accessor)
      .setSupportedPixelDepths({kOfxBitDepthFloat, "MyHostDepth", kOfxBitDepthHalf});
  const openfx::host::propsets::EffectDescriptor view(desc.accessor);
  CHECK(view.supportedPixelDepthsEnums() ==
        std::vector<openfx::PixelDepth>{openfx::PixelDepth::Float,
                                        openfx::PixelDepth::Half});
}

TEST_CASE(accessor_sets_an_enum_value_the_metadata_does_not_list) {
  using Components = openfx::EnumValue<PropId::OfxImageEffectPropComponents>;
  // YUVA is in the specification (ofxOld.h) but not in the metadata's list,
  // and a host may use a value of its own; the C API takes either.
  const char* hostComponents = "com.example.host.ComponentsXYZ";
  static_assert(Components::isValid(kOfxImageComponentRGBA));
  static_assert(!Components::isValid(kOfxImageComponentYUVA));
  CHECK(!Components::isValid(hostComponents));

  Props props("Image");
  props.accessor.set<PropId::OfxImageEffectPropComponents>(kOfxImageComponentYUVA);
  CHECK(std::string(props.accessor.get<PropId::OfxImageEffectPropComponents>()) ==
        kOfxImageComponentYUVA);
  openfx::host::propsets::Image(props.accessor).setComponents(hostComponents);
  CHECK(std::string(props.accessor.get<PropId::OfxImageEffectPropComponents>()) ==
        hostComponents);
}

// The typed string getters return a CStringView, so == compares the text. The
// host stores its own copy, at a different address from the literal it is
// compared with. A type that the caller asks for by name comes back as that type.
TEST_CASE(accessor_string_getters_compare_by_content) {
  Props props("Image");
  props.accessor.set<PropId::OfxImageEffectPropPixelDepth>(kOfxBitDepthFloat)
      .set<PropId::OfxImageEffectPropComponents>(kOfxImageComponentRGBA);
  const auto depth = props.accessor.get<PropId::OfxImageEffectPropPixelDepth>();
  static_assert(std::is_same_v<decltype(depth), const openfx::CStringView>);
  const char* literal = kOfxBitDepthFloat;
  CHECK(depth.c_str() != literal);
  CHECK(depth == literal);
  CHECK(depth == kOfxBitDepthFloat);
  CHECK(depth != kOfxBitDepthByte);

  const openfx::plugin::propsets::Image image(props.accessor);
  static_assert(std::is_same_v<decltype(image.pixelDepth()), openfx::CStringView>);
  CHECK(image.pixelDepth() == kOfxBitDepthFloat);
  CHECK(image.components() == kOfxImageComponentRGBA);

  // A getter's result can go back to a setter as it is.
  Props copy("Image");
  copy.accessor.set<PropId::OfxImageEffectPropPixelDepth>(depth).setRaw(
      kOfxImageEffectPropComponents, image.components());
  CHECK(copy.accessor.get<PropId::OfxImageEffectPropPixelDepth>() == kOfxBitDepthFloat);
  CHECK(copy.accessor.get<PropId::OfxImageEffectPropComponents>() ==
        kOfxImageComponentRGBA);

  static_assert(
      std::is_same_v<decltype(props.accessor.getRaw<const char*>(kOfxImagePropField)),
                     const char*>);
  static_assert(std::is_same_v<
                decltype(props.accessor.get<PropId::OfxParamPropDefault, const char*>()),
                const char*>);

  Props param("ParamString");
  const openfx::host::propsets::ParamString paramDesc(param.accessor);
  static_assert(
      std::is_same_v<decltype(paramDesc.icon()), std::array<openfx::CStringView, 2>>);
}

// The plugin writes an icon and the host reads it, so the getter is on the
// host side and the setter on the plugin side.
TEST_CASE(a_string_array_setter_takes_what_its_getter_returns) {
  Props from("ParamString");
  Props to("ParamString");
  openfx::plugin::propsets::ParamString(from.accessor).setIcon({"gain.svg", "gain.png"});
  const openfx::host::propsets::ParamString source(from.accessor);
  openfx::plugin::propsets::ParamString(to.accessor).setIcon(source.icon());
  const openfx::host::propsets::ParamString target(to.accessor);
  CHECK(target.icon()[0] == "gain.svg");
  CHECK(target.icon()[1] == "gain.png");
}

TEST_CASE(accessor_reports_a_propertys_dimension) {
  Props props("EffectDescriptor");
  // Known from the metadata, without asking the host.
  CHECK(props.accessor.getDimension<PropId::OfxImageEffectPropSupportsTiles>() == 1);
  // A variable dimension comes from the host, so it counts the values written so far.
  CHECK(props.accessor.getDimension<PropId::OfxImageEffectPropSupportedContexts>() == 0);
  props.accessor.setAll<PropId::OfxImageEffectPropSupportedContexts>(
      {kOfxImageEffectContextFilter});
  CHECK(props.accessor.getDimension<PropId::OfxImageEffectPropSupportedContexts>() == 1);
}

TEST_CASE(accessor_throws_property_not_found_for_a_missing_property) {
  Props props("ClipDescriptor");
  CHECK_THROWS_AS(props.accessor.get<PropId::OfxImageEffectPropFrameRate>(),
                  openfx::PropertyNotFoundException);
  CHECK_THROWS_AS(props.accessor.getRaw<int>(kMissing),
                  openfx::PropertyNotFoundException);
  try {
    props.accessor.getRaw<double>(kMissing);
  } catch (const openfx::OfxException& e) {
    CHECK(e.code() == kOfxStatErrUnknown);
    CHECK(std::string(e.what()).find(kMissing) != std::string::npos);
  }
}

// Every property is strict by default, including a property that the
// specification lets a host leave out.
TEST_CASE(accessor_is_strict_about_an_optional_property) {
  Props props("Image");  // has none of the host's properties
  const openfx::plugin::propsets::ImageEffectHost host(props.accessor);
  CHECK_THROWS_AS(host.supportsStrChoice(), openfx::PropertyNotFoundException);
  CHECK_THROWS_AS(host.nativeOrigin(), openfx::PropertyNotFoundException);
  CHECK(!host.soft().supportsStrChoice());
  CHECK(host.soft().nativeOrigin().empty());

  // A host that refuses a property: the plugin's write of an optional property
  // throws as any other write does, and soft() ignores the failure.
  openfx::plugin::propsets::EffectDescriptor desc(stubAccessor(kOfxStatErrUnknown));
  CHECK_THROWS_AS(desc.setPluginDescription("Gain"), openfx::PropertyNotFoundException);
  CHECK(thrownStatus([&] { desc.soft().setPluginDescription("Gain"); }) == kOfxStatOK);
}

// When a soft copy reads a property that the set does not have, it returns the
// single fallback value for the property's type, whichever getter is used, and
// logs nothing.
TEST_CASE(accessor_soft_read_of_a_missing_property_gives_one_fallback_per_type) {
  Props props("ClipDescriptor");  // declares none of the properties read below
  const PropertyAccessor a = props.accessor.soft();
  const tests::LogCapture log(openfx::Logger::Level::Debug);

  CHECK(a.get<PropId::OfxParamPropDigits>() == 0);
  CHECK(a.get<PropId::OfxParamPropDefault, int>() == 0);
  CHECK(a.getRaw<int>(kMissing) == 0);
  CHECK(a.get<PropId::OfxParamPropSecret>() == false);
  CHECK(a.get<PropId::OfxParamPropDefault, bool>() == false);
  CHECK(a.getRaw<bool>(kMissing) == false);

  CHECK(a.get<PropId::OfxImageEffectPropFrameRate>() == 0.0);
  CHECK(a.get<PropId::OfxParamPropDefault, double>() == 0.0);
  CHECK(a.getRaw<double>(kMissing) == 0.0);
  const OfxPointD size = a.getPointD<PropId::OfxParamPropInteractMinimumSize>();
  CHECK(size.x == 0.0);
  CHECK(size.y == 0.0);

  // Empty, never null, so a string can be used as it comes.
  CHECK(a.get<PropId::OfxParamPropHint>().empty());
  for (const char* text : {a.get<PropId::OfxParamPropDefault, const char*>(),
                           a.getRaw<const char*>(kMissing)}) {
    CHECK(text != nullptr);
    CHECK(text && *text == '\0');
  }

  CHECK(a.get<PropId::OfxParamPropDataPtr>() == nullptr);
  CHECK(a.getRaw<void*>(kMissing) == nullptr);

  CHECK(a.getDimensionRaw(kMissing) == 0);
  CHECK(a.getDimension<PropId::OfxParamPropChoiceOption>() == 0);
  CHECK(a.getAll<PropId::OfxParamPropChoiceOption>().empty());

  CHECK(log.messages.empty());
}

// A host may hold a property with no values until it knows the value, as it may
// hold a clip's colourspace until the clip's input is connected. A soft copy
// reads such a property as it reads a missing one, and find() returns
// std::nullopt, but exists() is true. An index past the values that a property
// holds is still an error.
TEST_CASE(accessor_soft_read_of_a_property_with_no_values_gives_the_fallback) {
  Props props("ClipDescriptor");
  props.set.define(kOfxImageClipPropColourspace, PropertySet::Type::String, 0);
  props.set.define(kOfxImageEffectPropRenderScale, PropertySet::Type::Double, 0);
  const PropertyAccessor soft = props.accessor.soft();
  const tests::LogCapture log(openfx::Logger::Level::Debug);

  CHECK(soft.get<PropId::OfxImageClipPropColourspace>().empty());
  CHECK(std::string(soft.getRaw<const char*>(kOfxImageClipPropColourspace)).empty());
  const OfxPointD scale = soft.getPointD<PropId::OfxImageEffectPropRenderScale>();
  CHECK(scale.x == 0.0);
  CHECK(scale.y == 0.0);
  CHECK(!props.accessor.find<PropId::OfxImageClipPropColourspace>());
  CHECK(!props.accessor.findRaw<const char*>(kOfxImageClipPropColourspace));
  CHECK(props.accessor.exists<PropId::OfxImageClipPropColourspace>());
  CHECK(log.messages.empty());

  // Read strictly, a property with no values is an error.
  CHECK(thrownStatus([&] {
          (void)props.accessor.get<PropId::OfxImageClipPropColourspace>();
        }) == kOfxStatErrBadIndex);

  props.accessor.set<PropId::OfxImageClipPropColourspace>("ACEScg");
  CHECK(soft.get<PropId::OfxImageClipPropColourspace>() == "ACEScg");
  CHECK(thrownStatus([&] { (void)soft.get<PropId::OfxImageClipPropColourspace>(1); }) ==
        kOfxStatErrBadIndex);
}

// When a soft copy writes or resets a property that the set refuses as unknown,
// nothing happens.
TEST_CASE(accessor_soft_write_or_reset_of_a_missing_property_does_nothing) {
  Props props("ClipDescriptor");
  props.accessor.soft().setRaw<int>(kMissing, 1).reset(kMissing);
  CHECK(!props.accessor.exists(kMissing));
}

// soft() leaves the accessor it was made from strict.
TEST_CASE(accessor_soft_copy_leaves_the_original_strict) {
  Props props("ClipDescriptor");  // declares none of the properties used below
  const PropertyAccessor soft = props.accessor.soft();
  CHECK(soft.get<PropId::OfxParamPropDigits>() == 0);
  CHECK_THROWS_AS(props.accessor.get<PropId::OfxParamPropDigits>(),
                  openfx::PropertyNotFoundException);
  CHECK_THROWS_AS(props.accessor.setRaw<int>(kMissing, 1),
                  openfx::PropertyNotFoundException);
  CHECK_THROWS_AS(props.accessor.reset(kMissing), openfx::PropertyNotFoundException);
}

// A soft copy chains as the original does, and each call on the copy is soft.
TEST_CASE(accessor_soft_copy_chains) {
  Props props("ClipDescriptor");
  props.accessor.soft()
      .setRaw(kMissing, 1)
      .set<PropId::OfxPropLabel>("Source")
      .setRaw(kMissing, 2);
  CHECK(props.accessor.get<PropId::OfxPropLabel>() == "Source");
}

// A soft copy accepts only a missing property, or one that has no values. For any
// other status from the suite, its getters, setters and raw calls throw.
TEST_CASE(accessor_soft_copy_throws_every_failure_but_a_missing_property) {
  for (const OfxStatus status :
       {kOfxStatFailed, kOfxStatErrBadHandle, kOfxStatErrBadIndex, kOfxStatErrValue,
        kOfxStatErrMemory, kOfxStatErrUnsupported}) {
    PropertyAccessor a = stubAccessor(status).soft();
    CHECK(thrownStatus([&] { a.get<PropId::OfxPropLabel>(); }) == status);
    CHECK(thrownStatus([&] { a.get<PropId::OfxParamPropDefault, double>(); }) == status);
    CHECK(thrownStatus([&] { a.getRaw<void*>(kMissing); }) == status);
    CHECK(thrownStatus([&] { a.getDimensionRaw(kMissing); }) == status);
    CHECK(thrownStatus([&] { a.getAll<PropId::OfxParamPropChoiceOption>(); }) == status);
    CHECK(thrownStatus([&] { a.set<PropId::OfxPropLabel>("x"); }) == status);
    CHECK(thrownStatus([&] { a.setRaw<double>(kMissing, 1.0); }) == status);
    CHECK(thrownStatus([&] { a.reset(kMissing); }) == status);
  }
  PropertyAccessor missing = stubAccessor(kOfxStatErrUnknown).soft();
  CHECK(thrownStatus([&] { missing.get<PropId::OfxPropLabel>(); }) == kOfxStatOK);
  CHECK(thrownStatus([&] { missing.set<PropId::OfxPropLabel>("x"); }) == kOfxStatOK);

  // The same from a real property set: an index past the end, the wrong type.
  Props props("ClipDescriptor");
  PropertyAccessor soft = props.accessor.soft();
  CHECK(thrownStatus([&] { soft.get<PropId::OfxPropName>(4); }) == kOfxStatErrBadIndex);
  CHECK(thrownStatus([&] { soft.getRaw<const char*>(kOfxImageClipPropOptional); }) ==
        kOfxStatErrValue);
  CHECK(thrownStatus([&] {
          soft.setRaw<const char*>(kOfxImageClipPropOptional, "yes");
        }) == kOfxStatErrValue);
}

// find() distinguishes a property that the set does not have (std::nullopt)
// from a property that holds the fallback value. Any other failure throws.
TEST_CASE(accessor_find_tells_a_missing_property_from_the_fallback) {
  Props props("ParamDouble");
  PropertyAccessor& a = props.accessor;
  a.set<PropId::OfxParamPropDigits>(0).set<PropId::OfxParamPropHint>("");
  const std::optional<int> digits = a.find<PropId::OfxParamPropDigits>();
  CHECK(digits.has_value() && *digits == 0);
  const std::optional<openfx::CStringView> hint = a.find<PropId::OfxParamPropHint>();
  CHECK(hint.has_value() && hint->empty());
  CHECK(!a.find<PropId::OfxImageEffectPropFrameRate>().has_value());
  CHECK(!a.find<PropId::OfxImagePropBounds>(2).has_value());

  a.set<PropId::OfxParamPropDefault, double>(0.5);
  CHECK((a.find<PropId::OfxParamPropDefault, double>() == 0.5));
  Props image("Image");
  CHECK(!(image.accessor.find<PropId::OfxParamPropDefault, double>().has_value()));

  CHECK(a.findRaw<int>(kOfxParamPropDigits) == 0);
  CHECK(!a.findRaw<double>(kMissing).has_value());
  static_assert(std::is_same_v<decltype(a.findRaw<const char*>(kMissing)),
                               std::optional<const char*>>);

  CHECK(thrownStatus([&] { a.find<PropId::OfxPropName>(4); }) == kOfxStatErrBadIndex);
  CHECK(thrownStatus([&] {
          stubAccessor(kOfxStatErrBadHandle).findRaw<int>(kMissing);
        }) == kOfxStatErrBadHandle);
  CHECK(thrownStatus([&] { a.soft().find<PropId::OfxPropName>(4); }) ==
        kOfxStatErrBadIndex);
}

TEST_CASE(accessor_throws_the_status_the_suite_returned) {
  Props props("ClipDescriptor");
  // The wrong type for a property that does exist: not "not found".
  try {
    props.accessor.getRaw<const char*>(kOfxImageClipPropOptional);
    CHECK(false);
  } catch (const openfx::PropertyNotFoundException&) {
    CHECK(false);
  } catch (const openfx::OfxException& e) {
    CHECK(e.code() == kOfxStatErrValue);
  }
  // An index past the end of a property that does exist.
  try {
    props.accessor.get<PropId::OfxPropName>(4);
    CHECK(false);
  } catch (const openfx::OfxException& e) {
    CHECK(e.code() == kOfxStatErrBadIndex);
  }
}

// A failed call is reported once, by the exception it throws, which carries
// the status and the property. Whoever catches the exception decides whether to
// log it.
TEST_CASE(accessor_throws_without_logging_first) {
  const tests::LogCapture log(openfx::Logger::Level::Debug);
  try {
    stubAccessor(kOfxStatErrBadIndex).get<PropId::OfxPropLabel>();
    CHECK(false);
  } catch (const openfx::OfxException& e) {
    CHECK(e.code() == kOfxStatErrBadIndex);
    const std::string what = e.what();
    CHECK(what.find(kOfxPropLabel) != std::string::npos);
    CHECK(what.find("kOfxStatErrBadIndex") != std::string::npos);
  }
  try {
    stubAccessor(kOfxStatErrValue).set<PropId::OfxPropLabel>("gain");
    CHECK(false);
  } catch (const openfx::OfxException& e) {
    CHECK(e.code() == kOfxStatErrValue);
    CHECK(std::string(e.what()).find("OfxPropLabel=gain") != std::string::npos);
  }
  CHECK_THROWS_AS(stubAccessor(kOfxStatErrUnknown).getRaw<double>(kMissing),
                  openfx::PropertyNotFoundException);
  CHECK_THROWS_AS(stubAccessor(kOfxStatErrMemory).getDimensionRaw(kMissing),
                  openfx::OfxException);
  CHECK(log.messages.empty());
}

TEST_CASE(accessor_reads_and_writes_by_name) {
  Props props("ParamDouble");
  PropertyAccessor& a = props.accessor;
  int owned = 0;
  a.setRaw<int>(kOfxParamPropDigits, 5)
      .setRaw<double>(kOfxParamPropIncrement, 0.5)
      .setRaw<const char*>(kOfxPropName, "gain")
      .setRaw<void*>(kOfxParamPropDataPtr, &owned);
  CHECK(a.getRaw<int>(kOfxParamPropDigits) == 5);
  CHECK(a.getRaw<double>(kOfxParamPropIncrement) == 0.5);
  CHECK(std::string(a.getRaw<const char*>(kOfxPropName)) == "gain");
  CHECK(a.getRaw<void*>(kOfxParamPropDataPtr) == &owned);
  CHECK(a.getDimensionRaw(kOfxParamPropInteractMinimumSize) == 2);
}

// setRaw takes a value of any type that the C API has a call for, and converts it.
TEST_CASE(accessor_writes_by_name_from_a_convertible_value) {
  Props props("ParamDouble");
  PropertyAccessor& a = props.accessor;
  int owned = 0;
  a.setRaw(kOfxParamPropSecret, true)
      .setRaw(kOfxParamPropDigits, 5L)
      .setRaw(kOfxParamPropIncrement, 0.5F)
      .setRaw(kOfxPropName, std::string("gain"))
      .setRaw(kOfxPropLabel, "Gain")
      .setRaw(kOfxParamPropDataPtr, &owned);
  CHECK(a.getRaw<bool>(kOfxParamPropSecret));
  CHECK(a.getRaw<int>(kOfxParamPropDigits) == 5);
  CHECK(a.getRaw<double>(kOfxParamPropIncrement) == 0.5);
  CHECK(std::string(a.getRaw<const char*>(kOfxPropName)) == "gain");
  CHECK(std::string(a.getRaw<const char*>(kOfxPropLabel)) == "Gain");
  CHECK(a.getRaw<void*>(kOfxParamPropDataPtr) == &owned);
  a.setRaw(kOfxParamPropDigits, 7U).setRaw(kOfxParamPropSecret, false);
  CHECK(a.getRaw<int>(kOfxParamPropDigits) == 7);
  CHECK(!a.getRaw<bool>(kOfxParamPropSecret));
}

// getRawN and setRawN call propGet*N and propSet*N. On a soft copy they accept a
// missing property, like every other call.
TEST_CASE(accessor_reads_and_writes_several_values_by_name) {
  Props descriptor("EffectDescriptor");
  const std::array<const char*, 2> contexts{kOfxImageEffectContextFilter,
                                            kOfxImageEffectContextGeneral};
  descriptor.accessor.setRawN(kOfxImageEffectPropSupportedContexts, 2, contexts.data());
  std::array<const char*, 2> gotContexts{};
  descriptor.accessor.getRawN(kOfxImageEffectPropSupportedContexts, 2,
                              gotContexts.data());
  CHECK(std::string(gotContexts[0]) == kOfxImageEffectContextFilter);
  CHECK(std::string(gotContexts[1]) == kOfxImageEffectContextGeneral);

  Props image("Image");
  const std::array<int, 4> bounds{1, 2, 3, 4};
  image.accessor.setRawN(kOfxImagePropBounds, 4, bounds.data());
  std::array<int, 4> gotBounds{};
  image.accessor.getRawN(kOfxImagePropBounds, 4, gotBounds.data());
  CHECK(gotBounds == bounds);
  const std::array<double, 2> scale{0.5, 0.25};
  image.accessor.setRawN(kOfxImageEffectPropRenderScale, 2, scale.data());
  std::array<double, 2> gotScale{};
  image.accessor.getRawN(kOfxImageEffectPropRenderScale, 2, gotScale.data());
  CHECK(gotScale == scale);

  Props param("ParamDouble");
  int owned = 0;
  const std::array<void*, 1> pointers{&owned};
  param.accessor.setRawN(kOfxParamPropDataPtr, 1, pointers.data());
  void* gotPointer = nullptr;
  param.accessor.getRawN(kOfxParamPropDataPtr, 1, &gotPointer);
  CHECK(gotPointer == &owned);

  std::array<double, 2> missing{7.0, 7.0};
  image.accessor.soft().getRawN(kMissing, 2, missing.data());
  CHECK(missing[0] == 0.0);
  CHECK(missing[1] == 0.0);
  std::array<const char*, 2> missingText{};
  image.accessor.soft().getRawN(kMissing, 2, missingText.data());
  CHECK(missingText[1] != nullptr && *missingText[1] == '\0');
  CHECK_THROWS_AS(image.accessor.getRawN(kMissing, 2, missing.data()),
                  openfx::PropertyNotFoundException);
  image.accessor.soft().setRawN(kMissing, 2, scale.data());
  CHECK_THROWS_AS(image.accessor.setRawN(kMissing, 2, scale.data()),
                  openfx::PropertyNotFoundException);
  CHECK(thrownStatus([&] {
          stubAccessor(kOfxStatErrBadIndex).soft().getRawN(kMissing, 2, missing.data());
        }) == kOfxStatErrBadIndex);
  CHECK(thrownStatus([&] {
          stubAccessor(kOfxStatErrValue).soft().setRawN(kMissing, 2, scale.data());
        }) == kOfxStatErrValue);
}

TEST_CASE(accessor_resets_a_property_to_its_default) {
  const double increment =
      Props("ParamDouble").accessor.get<PropId::OfxParamPropIncrement>();
  const int digits = Props("ParamDouble").accessor.get<PropId::OfxParamPropDigits>();
  Props props("ParamDouble");
  PropertyAccessor& a = props.accessor;
  a.set<PropId::OfxParamPropIncrement>(increment + 1)
      .reset<PropId::OfxParamPropIncrement>();
  CHECK(a.get<PropId::OfxParamPropIncrement>() == increment);
  a.setRaw(kOfxParamPropDigits, digits + 1).reset(kOfxParamPropDigits);
  CHECK(a.get<PropId::OfxParamPropDigits>() == digits);

  CHECK_THROWS_AS(a.reset(kMissing), openfx::PropertyNotFoundException);
  a.soft().reset(kMissing);
  CHECK(thrownStatus([&] {
          stubAccessor(kOfxStatErrBadHandle).soft().reset(kMissing);
        }) == kOfxStatErrBadHandle);
}

TEST_CASE(accessor_reports_whether_a_property_exists) {
  Props props("ClipDescriptor");
  static_assert(std::is_same_v<decltype(props.accessor.exists(kOfxPropName)), bool>);
  CHECK(props.accessor.exists(kOfxPropName));
  CHECK(props.accessor.exists<PropId::OfxPropName>());
  // Not a clip descriptor property, but a plugin may write it all the same.
  CHECK(!props.accessor.exists(kOfxPropTime));
  CHECK(!props.accessor.exists<PropId::OfxPropTime>());
  props.accessor.setRaw<double>(kOfxPropTime, 1);
  CHECK(props.accessor.exists(kOfxPropTime));
  CHECK(props.accessor.exists<PropId::OfxPropTime>());
  // Absence is the only failure that exists() reports as false.
  CHECK(thrownStatus([&] { stubAccessor(kOfxStatErrBadHandle).exists(kMissing); }) ==
        kOfxStatErrBadHandle);
}

// The handle and the suite are there for any call the accessor does not wrap.
TEST_CASE(accessor_hands_out_its_property_set_and_suite) {
  Props props("ClipDescriptor");
  CHECK(props.accessor.handle() == props.set.handle());
  CHECK(props.accessor.suite() == PropertySet::suite());
  CHECK(props.accessor.suite()->propSetString(props.accessor.handle(), kOfxPropName, 0,
                                              "Source") == kOfxStatOK);
  CHECK(std::string(props.accessor.get<PropId::OfxPropName>()) == "Source");
}

TEST_CASE(accessor_takes_its_suite_from_a_container) {
  PropertySet set("ClipDescriptor");
  openfx::SuiteContainer suites;
  suites.add(kOfxPropertySuite, 1, PropertySet::suite());
  PropertyAccessor accessor(set.handle(), suites);
  accessor.set<PropId::OfxPropName>("Source");
  CHECK(std::string(accessor.get<PropId::OfxPropName>()) == "Source");
}

TEST_CASE(accessor_without_a_property_suite_throws) {
  PropertySet set("ClipDescriptor");
  const openfx::SuiteContainer empty;
  CHECK_THROWS_AS(PropertyAccessor(set.handle(), empty), openfx::SuiteNotFoundException);
  CHECK_THROWS_AS(PropertyAccessor(set.handle(), nullptr),
                  openfx::SuiteNotFoundException);
}

TEST_CASE(interact_accessor_without_a_property_suite_throws) {
  OfxInteractHandle interact = nullptr;  // never dereferenced: the suites go first
  openfx::SuiteContainer suites;
  suites.add(kOfxInteractSuite, 1, stubInteractSuite());
  CHECK_THROWS_AS(PropertyAccessor(interact, suites), openfx::SuiteNotFoundException);
  CHECK_THROWS_AS(PropertyAccessor(interact, stubInteractSuite(), nullptr),
                  openfx::SuiteNotFoundException);
  // With both suites the accessor is built, as with the other constructors.
  suites.add(kOfxPropertySuite, 1, PropertySet::suite());
  PropertyAccessor accessor(interact, suites);
  accessor.set<PropId::OfxPropName>("overlay");
  CHECK(std::string(accessor.get<PropId::OfxPropName>()) == "overlay");
}

TEST_CASE(accessor_reports_which_types_a_property_supports) {
  static_assert(openfx::prop::exists<PropId::OfxPropName>());
  static_assert(!openfx::prop::exists<42>());
  static_assert(!openfx::prop::exists<kOfxStatOK>());
  CHECK(openfx::prop::supportsType<PropId::OfxPropName, const char*>());
  CHECK(!openfx::prop::supportsType<PropId::OfxPropName, double>());
  CHECK(openfx::prop::supportsType<PropId::OfxParamPropDefault, double>());
  CHECK(openfx::prop::supportsType<PropId::OfxParamPropDefault, const char*>());
  CHECK(openfx::prop::supportsType<PropId::OfxParamPropDigits, int>());
}

TEST_CASE(generated_multi_type_list_getters_read_every_value) {
  // ParamValue serves parameters of every type, so its getters of a
  // multi-type property take the type, and go through getAllTyped.
  Props props("ParamDouble");
  openfx::plugin::propsets::ParamDouble(props.accessor).setDefaultValue({1.5, 2.5});
  std::vector<double> all =
      openfx::host::propsets::ParamValue(props.accessor).defaultValueAll<double>();
  CHECK(all.size() == 2);
  CHECK(all[0] == 1.5);
  CHECK(all[1] == 2.5);
  CHECK(openfx::host::propsets::ParamDouble(props.accessor).defaultValueAll() == all);
}

namespace {
template <typename Set, typename Value, typename = void>
struct TakesDefault : std::false_type {};
template <typename Set, typename Value>
struct TakesDefault<
    Set, Value,
    std::void_t<decltype(std::declval<Set&>().setDefaultValue(std::declval<Value>()))>>
    : std::true_type {};
}  // namespace

// In a parameter type's own set, the properties whose type depends on the
// parameter's type, such as the default, take and return that type alone.
TEST_CASE(a_parameter_types_set_uses_its_value_type) {
  namespace plugin = openfx::plugin::propsets;
  static_assert(TakesDefault<plugin::ParamDouble, double>::value);
  static_assert(!TakesDefault<plugin::ParamDouble, const char*>::value);
  static_assert(TakesDefault<plugin::ParamString, const char*>::value);
  static_assert(!TakesDefault<plugin::ParamInteger, const char*>::value);
  static_assert(!std::is_same_v<plugin::ParamBytes, plugin::ParamBoolean>);

  Props props("ParamString");
  plugin::ParamString(props.accessor).setDefaultValue("text");
  const openfx::host::propsets::ParamString param(props.accessor);
  static_assert(std::is_same_v<decltype(param.defaultValue()), openfx::CStringView>);
  CHECK(param.defaultValue() == "text");
  const std::vector<openfx::CStringView> all = param.defaultValueAll();
  CHECK(all.size() == 1);
  CHECK(all[0] == "text");
}

// A single-type property of variable dimension has a <name>All() getter as
// well as the one that takes an index.
TEST_CASE(generated_single_type_list_getters_read_every_value) {
  Props props("EffectDescriptor");
  openfx::plugin::propsets::EffectDescriptor(props.accessor)
      .setSupportedContexts({kOfxImageEffectContextFilter, kOfxImageEffectContextGeneral})
      .setSupportedPixelDepths({kOfxBitDepthFloat});
  const openfx::host::propsets::EffectDescriptor desc(props.accessor);
  const std::vector<openfx::CStringView> contexts = desc.supportedContextsAll();
  CHECK(contexts.size() == 2);
  CHECK(contexts[0] == kOfxImageEffectContextFilter);
  CHECK(contexts[1] == kOfxImageEffectContextGeneral);
  CHECK(desc.supportedContexts(1) == kOfxImageEffectContextGeneral);
  CHECK(desc.supportedPixelDepthsAll().size() == 1);

  Props version("ImageEffectHost");
  openfx::host::propsets::ImageEffectHost(version.accessor).setVersion({1, 2, 3});
  const std::vector<int> numbers =
      openfx::plugin::propsets::ImageEffectHost(version.accessor).versionAll();
  CHECK((numbers == std::vector<int>{1, 2, 3}));
}

TEST_CASE(generated_append_setters_add_after_the_last_value) {
  Props props("EffectDescriptor");
  openfx::plugin::propsets::EffectDescriptor desc(props.accessor);
  desc.appendClipPreferencesSlaveParam("mode").appendClipPreferencesSlaveParam("depth");
  desc.setSupportedPixelDepths({kOfxBitDepthFloat})
      .appendSupportedPixelDepths(kOfxBitDepthShort);
  const std::vector<openfx::CStringView> slaves = desc.clipPreferencesSlaveParamAll();
  CHECK(slaves.size() == 2);
  CHECK(slaves[0] == "mode");
  CHECK(slaves[1] == "depth");
  CHECK(desc.supportedPixelDepthsAll().size() == 2);
  CHECK(desc.supportedPixelDepths(1) == kOfxBitDepthShort);
}

TEST_CASE(a_plugin_may_set_its_render_support_on_an_instance) {
  Props props("EffectInstance");
  openfx::plugin::propsets::EffectInstance(props.accessor)
      .setSupportsTiles(false)
      .setOpenGLRenderSupported("false")
      .setCudaStreamSupported("true");
  const openfx::host::propsets::EffectInstance instance(props.accessor);
  CHECK(instance.cudaStreamSupported() == "true");
  CHECK(!instance.supportsTiles());
  CHECK(instance.openGLRenderSupported() == "false");
}

TEST_CASE(generated_list_getters_read_a_missing_property_softly) {
  Props props("Image");  // declares neither of the properties read below
  const openfx::plugin::propsets::EffectInstance instance(props.accessor);
  const OfxPointD size = instance.soft().projectSize();
  CHECK(size.x == 0.0);
  CHECK(size.y == 0.0);
  CHECK_THROWS_AS(instance.projectSize(), openfx::PropertyNotFoundException);

  const openfx::host::propsets::ParamDouble param(props.accessor);
  CHECK(param.soft().defaultValueAll().empty());
  CHECK_THROWS_AS(param.defaultValueAll(), openfx::PropertyNotFoundException);

  const openfx::host::propsets::EffectDescriptor desc(props.accessor);
  CHECK(desc.soft().supportedContextsAll().empty());
  CHECK_THROWS_AS(desc.supportedContextsAll(), openfx::PropertyNotFoundException);
}

// A generated class's soft() is a copy of the same class, so calls on the copy
// chain, and each call is soft about a property that the set does not have.
TEST_CASE(generated_soft_copy_is_the_same_class) {
  // A host whose every call replies that it has no such property.
  const openfx::plugin::propsets::EffectDescriptor desc(stubAccessor(kOfxStatErrUnknown));
  static_assert(
      std::is_same_v<decltype(desc.soft()), openfx::plugin::propsets::EffectDescriptor>);
  CHECK(thrownStatus([&] {
          desc.soft().setLabel("Gain").setVersionLabel("1.0").setSupportsTiles(true);
        }) == kOfxStatOK);
  CHECK_THROWS_AS(openfx::plugin::propsets::EffectDescriptor(desc).setLabel("Gain"),
                  openfx::PropertyNotFoundException);

  Props props("Image");  // no descriptor properties at all
  const openfx::host::propsets::EffectDescriptor host(props.accessor);
  CHECK(host.soft().label().empty());
  CHECK_THROWS_AS(host.label(), openfx::PropertyNotFoundException);
}
