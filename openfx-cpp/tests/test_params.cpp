// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

// Tests of a parameter set's names as a plugin keeps them, its non-default
// values as a plugin logs them, valueOf() and setAt(), menus, the properties a
// plugin reads back after it sets them, find(), and defaults.

#include <ofxImageEffect.h>
#include <ofxParam.h>
#include <openfx/plugin/ofxEffect.h>
#include <openfx/plugin/ofxParam.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "fixture.h"
#include "harness.h"

namespace plugin = openfx::plugin;

namespace {

const plugin::Menu kMenu("mode", {{"add", "Add"},
                                  {"multiply", "Multiply"},
                                  {"screen", "Screen"}});

// The parameter suite of a host with no StrChoice parameters.
const OfxParameterSuiteV1* gHostParams = nullptr;
OfxParameterSuiteV1 noStrChoice(const OfxParameterSuiteV1* suite) {
  gHostParams = suite;
  OfxParameterSuiteV1 refusing = *suite;
  refusing.paramDefine = [](OfxParamSetHandle set, const char* type, const char* name,
                            OfxPropertySetHandle* props) -> OfxStatus {
    if (std::string_view(type) == kOfxParamTypeStrChoice)
      return kOfxStatErrUnknown;
    return gHostParams->paramDefine(set, type, name, props);
  };
  return refusing;
}

}  // namespace

TEST_CASE(a_param_set_remembers_the_names_defined_through_it_and_its_copies) {
  tests::Effect effect;
  std::vector<std::string> names;
  plugin::ParamSet params(effect.handle(), effect.suites);
  params.defineDouble("before");
  params.rememberNames(names).defineDouble("scale");
  plugin::ParamSet copy = params;
  copy.defineGroup("group");
  CHECK(names == std::vector<std::string>{"scale", "group"});
}

TEST_CASE(values_changed_gives_each_value_that_is_not_its_default) {
  tests::Effect effect;
  std::vector<std::string> names;
  plugin::ParamSet descriptor(effect.handle(), effect.suites);
  descriptor.rememberNames(names);
  descriptor.defineDouble("scale").setDefaultValue(1.0);
  descriptor.defineDouble2D("centre");
  descriptor.defineInt("count");
  descriptor.defineBoolean("on");
  descriptor.defineRGBA("gain");
  descriptor.defineString("caption");
  descriptor.defineGroup("group");

  tests::Instance instance(*effect.contextDescriptor);
  instance.create();
  plugin::ParamSet params(instance.handle(), effect.suites);
  CHECK(params.valuesChanged(names, 0.0).empty());

  params.get<plugin::DoubleParam>("scale").setValue(2.5);
  params.get<plugin::Double2DParam>("centre").setValue({0.5, 1.0 / 3.0});
  params.get<plugin::BooleanParam>("on").setValue(true);
  params.get<plugin::StringParam>("caption").setValue("two \"words\"");
  const std::string changed =
      "scale=2.5 centre=0.5,0.3333333333 on=1 caption=\"two \\\"words\\\"\"";
  CHECK(params.valuesChanged(names, 0.0) == changed);

  // A name that doesn't belong to a parameter can't be read.
  names.emplace_back("missing");
  CHECK(params.valuesChanged(names, 0.0) == changed + " missing=?");
}

TEST_CASE(set_at_keys_a_parameter_with_keys_and_sets_one_without) {
  tests::Effect effect;
  plugin::ParamSet descriptor(effect.handle(), effect.suites);
  descriptor.defineDouble("still");
  descriptor.defineDouble("keyed");
  tests::Instance instance(*effect.contextDescriptor);
  instance.create();
  plugin::ParamSet params(instance.handle(), effect.suites);

  auto still = params.get<plugin::DoubleParam>("still");
  plugin::setAt(still, 2.0, 0.5);
  CHECK(still.numKeys() == 0);
  CHECK(plugin::valueOf(still, std::nullopt) == 0.5);

  auto keyed = params.get<plugin::DoubleParam>("keyed");
  keyed.setValueAtTime(1.0, 1.0);
  plugin::setAt(keyed, 3.0, 3.0);
  CHECK(keyed.numKeys() == 2);
  CHECK(plugin::valueOf(keyed, 3.0) == 3.0);
  CHECK(plugin::valueOf(keyed, 1.0) == 1.0);
}

TEST_CASE(a_plugin_reads_back_the_parameter_properties_it_set) {
  tests::Effect effect;
  plugin::ParamSet descriptor(effect.handle(), effect.suites);
  descriptor.defineDouble("gain")
      .setDefaultValue(1.5)
      .setDisplayMax(4.0)
      .setLabel("Gain")
      .setSecret(true);

  tests::Instance instance(*effect.contextDescriptor);
  instance.create();
  plugin::ParamSet params(instance.handle(), effect.suites);
  const auto gain = params.get<plugin::DoubleParam>("gain");
  gain.common().setEnabled(false);
  CHECK(gain.common().label() == "Gain");
  CHECK(gain.common().secret());
  CHECK(!gain.common().enabled());
  CHECK(gain.accessor().defaultValue() == 1.5);
  CHECK(gain.accessor().displayMax() == 4.0);
}

TEST_CASE(find_gives_nothing_for_a_name_the_set_lacks) {
  tests::Effect effect;
  plugin::ParamSet params(effect.handle(), effect.suites);
  params.defineDouble("gain");
  CHECK(!params.find<plugin::DoubleParam>("nothing").has_value());
  const std::optional<plugin::DoubleParam> gain =
      params.find<plugin::DoubleParam>("gain");
  CHECK(gain.has_value());
  CHECK(gain->name() == "gain");
  CHECK_THROWS_AS(params.find<plugin::IntParam>("gain"), openfx::OfxException);
}

TEST_CASE(reset_to_default_sets_each_types_default) {
  tests::Effect effect;
  plugin::ParamSet descriptor(effect.handle(), effect.suites);
  descriptor.defineDouble2D("centre").setDefaultValue({0.25, 0.75});
  descriptor.define<plugin::StringParam>("title").setDefaultValue("Hello");
  descriptor.define<plugin::BooleanParam>("on").setDefaultValue(1);
  descriptor.defineDouble2D("spot")
      .setDefaultValue({0.5, 0.5})
      .setDefaultCoordinateSystem(kOfxParamCoordinatesNormalised);

  tests::Instance instance(*effect.contextDescriptor);
  instance.create();
  plugin::ParamSet params(instance.handle(), effect.suites);
  auto centre = params.get<plugin::Double2DParam>("centre");
  centre.setValue({3, 4});
  CHECK(centre.getDefault().x == 0.25 && centre.getDefault().y == 0.75);
  centre.resetToDefault();
  CHECK(centre.getValue().x == 0.25 && centre.getValue().y == 0.75);

  auto title = params.get<plugin::StringParam>("title");
  title.setValue("Goodbye");
  title.resetToDefault();
  CHECK(title.getValue() == "Hello");

  auto on = params.get<plugin::BooleanParam>("on");
  on.setValue(false);
  on.resetToDefault();
  CHECK(on.getValue());

  // A normalised default is in other coordinates from the value.
  CHECK_THROWS_AS(params.get<plugin::Double2DParam>("spot").resetToDefault(),
                  openfx::OfxException);
}

TEST_CASE(reset_to_default_keeps_the_keys) {
  tests::Effect effect;
  plugin::ParamSet descriptor(effect.handle(), effect.suites);
  descriptor.defineDouble("gain").setDefaultValue(1.0);
  tests::Instance instance(*effect.contextDescriptor);
  instance.create();
  plugin::ParamSet params(instance.handle(), effect.suites);
  auto gain = params.get<plugin::DoubleParam>("gain");
  gain.setValueAtTime(1.0, 2.0);
  gain.setValueAtTime(5.0, 3.0);
  gain.resetToDefault();
  CHECK(gain.numKeys() >= 2);
  gain.deleteAllKeys();
  gain.resetToDefault();
  CHECK(gain.numKeys() == 0);
  CHECK(gain.getValue() == 1.0);
}

TEST_CASE(only_a_double_parameter_has_a_normalised_default) {
  tests::Effect effect;
  plugin::ParamSet descriptor(effect.handle(), effect.suites);
  // The coordinate system means nothing to a colour, so resetToDefault()
  // doesn't read it, even where a set has it.
  descriptor.defineRGB("tint")
      .setDefaultValue(OfxRGBColourD{1, 0.5, 0})
      .props()
      .setRaw(kOfxParamPropDefaultCoordinateSystem, kOfxParamCoordinatesNormalised);
  tests::Instance instance(*effect.contextDescriptor);
  instance.create();
  plugin::ParamSet params(instance.handle(), effect.suites);
  auto tint = params.get<plugin::RGBParam>("tint");
  CHECK(tint.props().getRaw<const char*>(kOfxParamPropDefaultCoordinateSystem) ==
        std::string_view(kOfxParamCoordinatesNormalised));
  tint.setValue({0, 0, 0});
  tint.resetToDefault();
  CHECK(tint.getValue().g == 0.5);
}

TEST_CASE(defaults_and_limits_take_the_parameters_value_type) {
  tests::Effect effect;
  plugin::ParamSet descriptor(effect.handle(), effect.suites);
  descriptor.defineRGB("tint")
      .setDefaultValue(OfxRGBColourD{0.25, 0.5, 0.75})
      .setMin(OfxRGBColourD{0, 0, 0})
      .setMax(OfxRGBColourD{2, 2, 2});
  descriptor.defineRGBA("fill").setDefaultValue(OfxRGBAColourD{0.1, 0.2, 0.3, 0.4});
  descriptor.defineDouble2D("centre")
      .setDefaultValue(OfxPointD{0.5, 0.25})
      .setDisplayMin(OfxPointD{-1, -2})
      .setDisplayMax(OfxPointD{1, 2});
  descriptor.defineInt2D("origin").setDefaultValue(OfxPointI{3, 4});
  descriptor.defineDouble3D("rotation").setDefaultValue(openfx::Ofx3DPointD{1, 2, 3});
  descriptor.defineInt3D("cell").setDefaultValue(openfx::Ofx3DPointI{5, 6, 7});
  descriptor.defineBoolean("on").setDefaultValue(true);
  const std::string title = "Title";
  descriptor.defineString("title").setDefaultValue(title);
  descriptor.defineString("note").setDefaultValue(
      std::string_view("Note, cut").substr(0, 4));
  descriptor.defineStrChoice("mode")
      .setChoiceOption(std::string("Add"), 0)
      .setChoiceEnum(std::string_view("add"), 0)
      .setDefaultValue(std::string("add"));
  // The earlier forms still work: a list of values, and a container.
  descriptor.defineDouble2D("size").setDefaultValue({10.0, 20.0});
  descriptor.defineInt3D("steps").setDefaultValue(std::vector<int>{1, 2, 3});

  tests::Instance instance(*effect.contextDescriptor);
  instance.create();
  plugin::ParamSet params(instance.handle(), effect.suites);
  const auto tint = params.get<plugin::RGBParam>("tint");
  CHECK(tint.getDefault().g == 0.5);
  CHECK(tint.accessor().maxAll() == std::vector<double>{2, 2, 2});
  CHECK(params.get<plugin::RGBAParam>("fill").getDefault().a == 0.4);
  const auto centre = params.get<plugin::Double2DParam>("centre");
  CHECK(centre.getDefault().x == 0.5 && centre.getDefault().y == 0.25);
  CHECK(centre.accessor().displayMin(1) == -2);
  CHECK(params.get<plugin::Int2DParam>("origin").getDefault().y == 4);
  CHECK(params.get<plugin::Double3DParam>("rotation").getDefault().z == 3);
  const openfx::Ofx3DPointI cell = params.get<plugin::Int3DParam>("cell").getValue();
  CHECK(cell.x == 5 && cell.y == 6 && cell.z == 7);
  const auto on = params.get<plugin::BooleanParam>("on");
  CHECK(on.getDefault());
  CHECK(on.accessor().defaultValue());
  CHECK(params.get<plugin::StringParam>("title").getDefault() == "Title");
  CHECK(params.get<plugin::StringParam>("note").getDefault() == "Note");
  CHECK(params.get<plugin::StrChoiceParam>("mode").getValue() == "add");
  CHECK(params.get<plugin::Double2DParam>("size").getDefault().y == 20.0);
  CHECK(params.get<plugin::Int3DParam>("steps").getDefault().z == 3);
}

TEST_CASE(a_menu_is_a_str_choice_where_the_host_takes_one) {
  tests::Effect effect;
  plugin::ParamSet descriptor(effect.handle(), effect.suites);
  const plugin::Menu::Defined defined = kMenu.define(descriptor, "multiply");
  CHECK(defined.strChoice);
  defined.common().setLabel("Mode");
  defined.value().setAnimates(false);

  tests::Instance instance(*effect.contextDescriptor);
  instance.create();
  plugin::ParamSet params(instance.handle(), effect.suites);
  CHECK(kMenu.valueOf(params) == "multiply");
  kMenu.setAt(params, std::nullopt, "screen");
  CHECK(kMenu.valueOf(params, 0.0) == "screen");
  CHECK(params.get<plugin::StrChoiceParam>("mode").getValue() == "screen");
  CHECK(std::string(params.get<plugin::ParamBase>("mode")
                        .props()
                        .get<openfx::PropId::OfxPropLabel>()) == "Mode");
}

TEST_CASE(a_menu_is_a_choice_where_the_host_refuses_a_str_choice) {
  tests::Effect effect;
  const OfxParameterSuiteV1 refusing =
      noStrChoice(effect.suites.get<OfxParameterSuiteV1>());
  plugin::ParamSet descriptor(effect.handle(), effect.suites.get<OfxImageEffectSuiteV1>(),
                              &refusing, effect.suites.get<OfxPropertySuiteV1>());
  CHECK(!kMenu.define(descriptor, "screen").strChoice);
  // A later menu doesn't need to try, nor does a menu that mustn't be a StrChoice.
  CHECK(!plugin::Menu("other", {{"a", "A"}}).define(descriptor, "a", false).strChoice);

  tests::Instance instance(*effect.contextDescriptor);
  instance.create();
  plugin::ParamSet params(instance.handle(), effect.suites);
  CHECK(kMenu.valueOf(params) == "screen");
  CHECK(params.get<plugin::ChoiceParam>("mode").getValue() == 2);
  kMenu.setAt(params, 0.0, "add");
  CHECK(kMenu.valueOf(params) == "add");
  CHECK(params.get<plugin::ChoiceParam>("mode").getValue() == 0);
}

TEST_CASE(a_menu_defaults_to_its_first_option_and_refuses_an_id_it_lacks) {
  tests::Effect effect;
  plugin::ParamSet descriptor(effect.handle(), effect.suites);
  kMenu.define(descriptor, "missing");
  tests::Instance instance(*effect.contextDescriptor);
  instance.create();
  plugin::ParamSet params(instance.handle(), effect.suites);
  CHECK(kMenu.valueOf(params) == "add");
  bool refused = false;
  try {
    kMenu.setAt(params, std::nullopt, "missing");
  } catch (const openfx::OfxException& e) {
    refused = e.code() == kOfxStatErrValue;
  }
  CHECK(refused);
  CHECK(kMenu.valueOf(params) == "add");
}

TEST_CASE(a_str_choice_takes_a_choice_order) {
  tests::Effect effect;
  plugin::ParamSet descriptor(effect.handle(), effect.suites);
  descriptor.defineStrChoice("mode")
      .setChoiceOption({"Add", "Screen", "Multiply"})
      .setChoiceEnum({"add", "screen", "multiply"})
      .setChoiceOrder({0, 2, 1});

  tests::Instance instance(*effect.contextDescriptor);
  instance.create();
  plugin::ParamSet params(instance.handle(), effect.suites);
  CHECK(params.get<plugin::StrChoiceParam>("mode").accessor().choiceOrderAll() ==
        std::vector<int>{0, 2, 1});
}

TEST_CASE(a_descriptor_sets_its_labels_and_ranges_at_once) {
  tests::Effect effect;
  plugin::ParamSet params(effect.handle(), effect.suites);
  const auto centre = params.defineDouble2D("centre")
                          .setLabels("Centre", "Ctr", "Centre of the effect")
                          .setRange(-1, 2)
                          .setDisplayRange(0, 1);
  CHECK(centre.label() == "Centre");
  CHECK(centre.shortLabel() == "Ctr");
  CHECK(centre.longLabel() == "Centre of the effect");
  CHECK(centre.minAll() == std::vector<double>{-1, -1});
  CHECK(centre.maxAll() == std::vector<double>{2, 2});
  CHECK(centre.displayMinAll() == std::vector<double>{0, 0});
  CHECK(centre.displayMaxAll() == std::vector<double>{1, 1});

  const auto gain = params.defineRGBA("gain").setRange(0, 4);
  CHECK(gain.maxAll() == std::vector<double>{4, 4, 4, 4});
  const auto count = params.defineInt("count").setRange(1, 10).setDisplayRange(1, 5);
  CHECK(count.min() == 1 && count.max() == 10 && count.displayMax() == 5);
}

// A parameter of several values also takes its range as its value type, with a
// minimum and a maximum for each value.
TEST_CASE(a_descriptor_sets_its_range_as_its_value_type) {
  tests::Effect effect;
  plugin::ParamSet params(effect.handle(), effect.suites);
  const auto size = params.defineInt2D("size")
                        .setRange(OfxPointI{1, 2}, OfxPointI{100, 200})
                        .setDisplayRange(OfxPointI{1, 2}, OfxPointI{10, 20});
  CHECK(size.minAll() == std::vector<int>{1, 2});
  CHECK(size.maxAll() == std::vector<int>{100, 200});
  CHECK(size.displayMaxAll() == std::vector<int>{10, 20});
  const auto offset = params.defineDouble3D("offset").setRange(
      openfx::Ofx3DPointD{-1, -2, -3}, openfx::Ofx3DPointD{1, 2, 3});
  CHECK(offset.maxAll() == std::vector<double>{1, 2, 3});
  const auto tint = params.defineRGB("tint").setDisplayRange(OfxRGBColourD{0, 0, 0},
                                                             OfxRGBColourD{1, 0.5, 0.25});
  CHECK(tint.displayMaxAll() == std::vector<double>{1, 0.5, 0.25});
  const auto gain =
      params.defineRGBA("gain").setRange(OfxRGBAColourD{0, 0, 0, 0}, {4, 4, 4, 1});
  CHECK(gain.maxAll() == std::vector<double>{4, 4, 4, 1});
}

TEST_CASE(a_page_takes_a_parameter_descriptor_as_a_child) {
  tests::Effect effect;
  plugin::ParamSet params(effect.handle(), effect.suites);
  const auto scale = params.defineDouble("scale");
  const auto page = params.definePage("Main").appendPageChild(scale).appendPageChild(
      params.defineBoolean("on"));
  std::vector<std::string> children;
  for (openfx::CStringView child : page.pageChildAll()) children.emplace_back(child);
  CHECK(children == std::vector<std::string>{"scale", "on"});
}

TEST_CASE(a_descriptor_sets_a_support_flag_from_a_bool_or_a_string) {
  tests::Effect effect;
  const plugin::ImageEffect wrapped(effect.handle(), effect.suites);
  plugin::propsets::EffectDescriptor plugin = wrapped.descriptor();
  plugin.setCudaRenderSupported(true);
  CHECK(plugin.cudaRenderSupported() == "true");
  plugin.setCudaRenderSupported(false);
  CHECK(plugin.cudaRenderSupported() == "false");
  // A string is the value itself, never a pointer read as a bool.
  plugin.setCudaRenderSupported("false");
  CHECK(plugin.cudaRenderSupported() == "false");
  plugin.setOpenGLRenderSupported("needed");
  CHECK(plugin.openGLRenderSupported() == "needed");
}
