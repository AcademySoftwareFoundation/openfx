// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

// The generated property metadata: the definitions, the per-set and per-action
// tables, and the compile-time traits over them.

#include <ofxCore.h>
#include <ofxImageEffect.h>
#include <ofxKeySyms.h>
#include <ofxParam.h>
#include <openfx/host/ofxPropSetAccessors.h>
#include <openfx/ofxPropsAccess.h>
#include <openfx/ofxPropsBySet.h>
#include <openfx/ofxPropsMetadata.h>
#include <openfx/plugin/ofxPropSetAccessors.h>

#include <algorithm>
#include <array>
#include <string>
#include <string_view>

#include "harness.h"

using openfx::PropId;
using openfx::PropType;

TEST_CASE(metadata_finds_a_property_definition_by_name) {
  const openfx::PropDef* def = openfx::find_prop_def(kOfxPropName);
  CHECK(def != nullptr);
  CHECK(std::string_view(def->name) == kOfxPropName);
  CHECK(def->dimension == 1);
  CHECK(def->supportedTypes.size() == 1);
  CHECK(def->supportedTypes[0] == PropType::String);

  const openfx::PropDef* window = openfx::find_prop_def(kOfxImageEffectPropRenderWindow);
  CHECK(window != nullptr);
  CHECK(window->dimension == 4);
  CHECK(window->supportedTypes[0] == PropType::Int);
}

TEST_CASE(metadata_does_not_find_a_property_it_has_no_definition_for) {
  CHECK(openfx::find_prop_def("OrgExampleHostPropOfOurOwn") == nullptr);
  CHECK(openfx::find_prop_def("") == nullptr);
  // The name search is exact, not a prefix match.
  CHECK(openfx::find_prop_def("OfxPropNam") == nullptr);
  CHECK(openfx::find_prop_def("OfxPropNameExtra") == nullptr);
}

TEST_CASE(metadata_property_definitions_are_sorted_by_name) {
  CHECK(openfx::assertions::prop_defs_sorted);
  bool sorted = true;
  for (size_t i = 1; i < openfx::prop_defs.Size; ++i)
    sorted = sorted && std::string_view(openfx::prop_defs[i - 1].name) <
                           std::string_view(openfx::prop_defs[i].name);
  CHECK(sorted);
  // Every definition is therefore reachable by its own name.
  bool allFound = true;
  for (size_t i = 0; i < openfx::prop_defs.Size; ++i)
    allFound = allFound &&
               openfx::find_prop_def(openfx::prop_defs[i].name) == &openfx::prop_defs[i];
  CHECK(allFound);
}

TEST_CASE(metadata_indexes_the_definitions_by_property_id) {
  CHECK(std::string_view(openfx::prop_defs[PropId::OfxPropLabel].name) == kOfxPropLabel);
  CHECK(std::string_view(openfx::prop_defs[PropId::OfxImageEffectPropRenderScale].name) ==
        kOfxImageEffectPropRenderScale);
  CHECK(static_cast<size_t>(PropId::NProps) == openfx::prop_defs.Size);
  // A handful of names in the OFX headers do carry their "k": the metadata
  // repeats what the header says rather than correcting it.
  CHECK(openfx::find_prop_def(kOfxPropKeySym) != nullptr);
  CHECK(std::string_view(openfx::prop_defs[PropId::OfxPropKeySym].name) ==
        kOfxPropKeySym);
}

TEST_CASE(metadata_lists_the_properties_of_a_property_set) {
  const auto clip = openfx::prop_sets.find("ClipDescriptor");
  CHECK(clip != openfx::prop_sets.end());
  bool foundName = false;
  for (const openfx::Prop& prop : clip->second)
    if (std::string_view(prop.name) == kOfxPropName) {
      foundName = true;
      CHECK(prop.plugin_write);
      CHECK(!prop.host_write);
      CHECK(&prop.def == &openfx::prop_defs[PropId::OfxPropName]);
    }
  CHECK(foundName);

  // The same property is the host's to write on a clip instance.
  const auto instance = openfx::prop_sets.find("ClipInstance");
  CHECK(instance != openfx::prop_sets.end());
  for (const openfx::Prop& prop : instance->second)
    if (std::string_view(prop.name) == kOfxPropName) {
      CHECK(prop.host_write);
      CHECK(!prop.plugin_write);
    }
}

TEST_CASE(metadata_has_no_properties_for_an_unknown_property_set) {
  CHECK(openfx::prop_sets.find("NoSuchPropertySet") == openfx::prop_sets.end());
  CHECK(openfx::prop_sets.find("ParamsDouble") != openfx::prop_sets.end());
  CHECK(openfx::prop_sets.find("Image") != openfx::prop_sets.end());
}

TEST_CASE(metadata_gives_each_parameter_type_its_own_property_set) {
  CHECK(openfx::param_type_prop_sets.size() == 18);
  for (const auto& [type, set] : openfx::param_type_prop_sets)
    CHECK(openfx::prop_sets.find(set) != openfx::prop_sets.end());
  CHECK(openfx::param_type_prop_sets.at(kOfxParamTypeInteger) == "ParamsInteger");
  CHECK(openfx::param_type_prop_sets.at(kOfxParamTypeDouble2D) == "ParamsDouble2D");
  CHECK(openfx::param_type_prop_sets.at(kOfxParamTypeDouble3D) == "ParamsDouble3D");
}

// A parametric parameter's default curve is set through the parametric
// parameter suite, so its set has the value properties other than the default,
// each once.
TEST_CASE(metadata_gives_a_parametric_parameter_no_default) {
  const auto& props = openfx::prop_sets.at("ParamsParametric");
  const auto count = [&](std::string_view name) {
    return std::count_if(props.begin(), props.end(),
                         [&](const openfx::Prop& prop) { return prop.name == name; });
  };
  CHECK(count(kOfxParamPropDefault) == 0);
  CHECK(count(kOfxParamPropAnimates) == 1);
  CHECK(count(kOfxParamPropIsAnimating) == 1);
}

TEST_CASE(metadata_lists_the_arguments_of_an_action) {
  using Key = std::array<std::string_view, 2>;
  const auto render =
      openfx::action_props.find(Key{kOfxImageEffectActionRender, "inArgs"});
  CHECK(render != openfx::action_props.end());
  const auto& args = render->second;
  const auto find = [&args](const char* name) -> const openfx::Prop* {
    const auto it = std::find_if(args.begin(), args.end(), [name](const auto& candidate) {
      return std::string_view(candidate.name) == name;
    });
    return it == args.end() ? nullptr : &*it;
  };
  CHECK(find(kOfxPropTime));
  CHECK(find(kOfxImageEffectPropRenderWindow));
  CHECK(find(kOfxImageEffectPropRenderScale));
  CHECK(!find(kOfxImageEffectPropRegionOfDefinition));
  // The host writes inArgs, and may leave out what the metadata marks optional.
  CHECK(find(kOfxPropTime)->host_write && !find(kOfxPropTime)->plugin_write);
  CHECK(!find(kOfxPropTime)->host_optional);
  CHECK(find(kOfxImageEffectPropCudaEnabled)->host_optional);

  CHECK(openfx::action_props.find(Key{kOfxImageEffectActionRender, "outArgs"}) ==
        openfx::action_props.end());
  CHECK(openfx::action_props.find(Key{"OfxActionNoSuchThing", "inArgs"}) ==
        openfx::action_props.end());
  CHECK(openfx::action_props.find(Key{kOfxImageEffectActionGetRegionOfDefinition,
                                      "outArgs"}) != openfx::action_props.end());
}

TEST_CASE(metadata_carries_the_spec_defaults) {
  CHECK(std::string_view(
            openfx::prop_defs[PropId::OfxImageEffectPropSupportsTiles].defaults[0]) ==
        "1");
  CHECK(std::string_view(openfx::prop_defs[PropId::OfxParamPropDigits].defaults[0]) ==
        "2");
  // One default per dimension where the spec gives one per dimension.
  const openfx::PropDef& size =
      openfx::prop_defs[PropId::OfxParamPropInteractMinimumSize];
  CHECK(size.dimension == 2);
  CHECK(size.defaults.size() == 2);
  CHECK(std::string_view(size.defaults[1]) == "10.0");
  // Most properties have no defaults.
  CHECK(openfx::prop_defs[PropId::OfxPropLabel].defaults.empty());
}

TEST_CASE(metadata_carries_the_enum_values_of_an_enum_property) {
  const openfx::PropDef& field =
      openfx::prop_defs[PropId::OfxImageClipPropFieldExtraction];
  CHECK(field.supportedTypes[0] == PropType::Enum);
  CHECK(field.enumValues.size() == 6);
  CHECK(std::string_view(field.enumValues[0]) == kOfxImageFieldNone);
  CHECK(std::string_view(field.enumValues[1]) == kOfxImageFieldLower);
  // A plain string property has no enum values.
  CHECK(openfx::prop_defs[PropId::OfxPropLabel].enumValues.empty());
}

TEST_CASE(metadata_enum_values_are_reachable_through_EnumValue) {
  using Field = openfx::EnumValue<PropId::OfxImageClipPropFieldExtraction>;
  CHECK(Field::size() == 6);
  CHECK(std::string_view(Field::get(1)) == kOfxImageFieldLower);
  CHECK(Field::isValid(kOfxImageFieldUpper));
  CHECK(!Field::isValid("OfxFieldSideways"));
  static_assert(Field::size() == 6, "the field extraction values are a fixed list");
  static_assert(Field::get(0) != nullptr, "and are known at compile time");

  using Style = openfx::EnumValue<PropId::OfxImageEffectPropColourManagementStyle>;
  CHECK(Style::isValid(kOfxImageEffectColourManagementCore));
  CHECK(Style::size() == 5);
}

TEST_CASE(metadata_traits_give_each_property_its_native_type) {
  static_assert(
      std::is_same_v<openfx::PropTraits_t<PropId::OfxPropName>::type, const char*>);
  static_assert(
      std::is_same_v<openfx::PropTraits_t<PropId::OfxParamPropDigits>::type, int>);
  static_assert(
      std::is_same_v<openfx::PropTraits_t<PropId::OfxParamPropIncrement>::type, double>);
  static_assert(
      std::is_same_v<openfx::PropTraits_t<PropId::OfxParamPropDataPtr>::type, void*>);
  static_assert(
      std::is_same_v<openfx::PropTraits_t<PropId::OfxParamPropSecret>::type, bool>);
  static_assert(!openfx::PropTraits_t<PropId::OfxPropName>::is_multitype);
  static_assert(openfx::PropTraits_t<PropId::OfxParamPropDefault>::is_multitype);
  static_assert(
      std::is_same_v<openfx::PropTypeToNative<PropType::Enum>::type, const char*>);
  static_assert(std::is_same_v<openfx::PropTypeToNative<PropType::Bool>::type, int>);
  CHECK(openfx::PropTraits_t<PropId::OfxPropName>::def.dimension == 1);
  // The traits carry the dimension as a constant of their own, for the
  // accessors' overload constraints.
  static_assert(openfx::PropTraits_t<PropId::OfxImagePropBounds>::dimension == 4);
  static_assert(
      openfx::PropTraits_t<PropId::OfxImageEffectPropSupportedContexts>::dimension == 0);
  CHECK(openfx::PropTraits_t<PropId::OfxImagePropBounds>::dimension ==
        openfx::PropTraits_t<PropId::OfxImagePropBounds>::def.dimension);
}

TEST_CASE(metadata_getter_names_keep_their_acronyms) {
  // Taking each getter's address is the test: the code has to compile, so each
  // getter name must keep its acronym intact.
  namespace propsets = openfx::plugin::propsets;
  const auto named = [](auto getter) { return getter != nullptr; };
  CHECK(named(&propsets::EffectInstance::ocioConfig));
  CHECK(named(&propsets::EffectInstance::ocioDisplay));
  CHECK(named(&propsets::EffectInstance::ocioView));
  CHECK(named(&propsets::EffectInstance::openGLRenderSupported));
  CHECK(named(&propsets::EffectInstance::cpuRenderSupported));
  CHECK(named(&propsets::ImageEffectHost::openCLSupported));
  CHECK(named(&propsets::ImageEffectHost::cudaStreamSupported));
  CHECK(named(&propsets::ImageEffectActionRender_InArgs::openCLSupported));
}

TEST_CASE(metadata_accessor_names_keep_the_qualifiers_a_reader_needs) {
  // Where a property's string value differs from its #define, the accessor
  // and the PropId follow the #define, which is the name C code uses. A
  // qualifier that is not the object stays in the name.
  namespace plugin = openfx::plugin::propsets;
  namespace host = openfx::host::propsets;
  const auto named = [](auto getter) { return getter != nullptr; };
  CHECK(named(&plugin::EffectInstance::projectPixelAspectRatio));
  CHECK(named(&plugin::ClipInstance::pixelAspectRatio));
  CHECK(named(&host::EffectDescriptor::openGLPixelDepth));
  CHECK(named(&host::EffectDescriptor::supportsMultipleClipDepths));
  static_assert(
      openfx::PropTraits_t<openfx::PropId::OfxImageEffectPropProjectPixelAspectRatio>::def
          .name == std::string_view(kOfxImageEffectPropProjectPixelAspectRatio));
  CHECK(named(&host::EffectDescriptor::renderThreadSafety));
  CHECK(named(&plugin::InteractActionPenDown_InArgs::penPosition));
  // Two properties whose accessors would share a name each keep their object.
  CHECK(named(&plugin::ParamsDouble::type));
  CHECK(named(&plugin::ParamsDouble::paramType));
}
