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
