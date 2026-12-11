// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

// The plugin side used alongside plain C code. The tests cover an action that
// the dispatchers have no virtual for, overlays wired up by hand, wrappers built
// from a container made on the spot, a main entry written by hand, and several
// plugins in one binary.

#include <ofxCore.h>
#include <ofxDialog.h>
#include <ofxGPURender.h>
#include <ofxImageEffect.h>
#include <ofxParametricParam.h>
#include <openfx/host/ofxDrawSuiteHost.h>
#include <openfx/host/ofxEffect.h>
#include <openfx/host/ofxInteract.h>
#include <openfx/host/ofxPropertySet.h>
#include <openfx/ofxPropsBySet.h>
#include <openfx/ofxSuites.h>
#include <openfx/plugin/ofxInteract.h>
#include <openfx/plugin/ofxPluginBase.h>

#include <algorithm>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include "fixture.h"
#include "harness.h"
#include "log_capture.h"

namespace plugin = openfx::plugin;
namespace host = openfx::host;

namespace {

// One call to otherAction, as it arrived.
struct RawCall {
  std::string action;
  const void* handle;
  OfxPropertySetHandle inArgs;
  OfxPropertySetHandle outArgs;
};

// An effect that renders, and records every action that has no virtual.
class Hooked : public plugin::ImageEffectPlugin {
 public:
  std::vector<RawCall> other;
  bool rendered = false;

 protected:
  OfxStatus render(plugin::ImageEffect&, plugin::ActionArgs&) override {
    rendered = true;
    return kOfxStatOK;
  }
  OfxStatus otherAction(const char* action, const void* handle,
                        OfxPropertySetHandle inArgs,
                        OfxPropertySetHandle outArgs) override {
    other.push_back({action, handle, inArgs, outArgs});
    return kOfxStatOK;
  }
};

// An overlay that records every action, both those with a virtual and those
// without one.
class HookedOverlay : public plugin::InteractPlugin<HookedOverlay> {
 public:
  std::vector<std::string> ran;
  std::vector<RawCall> other;

 protected:
  OfxStatus describe(plugin::Interact&) override {
    ran.emplace_back("describe");
    return kOfxStatOK;
  }
  OfxStatus otherAction(const char* action, const void* handle,
                        OfxPropertySetHandle inArgs,
                        OfxPropertySetHandle outArgs) override {
    other.push_back({action, handle, inArgs, outArgs});
    return kOfxStatOK;
  }
};

// An overlay reached only through its main entry, as a host reaches any
// overlay. The main entry dispatches to the class's instance().
class EntryOverlay : public plugin::InteractPlugin<EntryOverlay> {
 public:
  int described = 0;

 protected:
  OfxStatus describe(plugin::Interact&) override {
    ++described;
    return kOfxStatOK;
  }
};

// The container that a plugin which keeps its suites in globals builds to hand
// to a wrapper or an overlay. The container is made on the spot, and is gone by
// the time the wrapper or overlay uses it.
openfx::SuiteContainer suitesOnTheSpot() {
  openfx::SuiteContainer suites;
  suites.add(kOfxPropertySuite, 1, host::PropertySet::suite());
  suites.add(kOfxImageEffectSuite, 1, host::effectSuite());
  suites.add(kOfxParameterSuite, 1, host::paramSuite());
  suites.add(kOfxInteractSuite, 1, host::interactSuite());
  return suites;
}

}  // namespace

// ---------------------------------------------------------------------------
// otherAction
// ---------------------------------------------------------------------------

TEST_CASE(other_action_gets_the_opengl_context_actions_as_the_host_passed_them) {
  tests::Effect effect;
  Hooked hooked;
  hooked.setHost(effect.host.ofx());
  CHECK(hooked.dispatch(kOfxActionLoad, nullptr, nullptr, nullptr) ==
        kOfxStatReplyDefault);

  host::PropertySet in;
  CHECK(hooked.dispatch(kOfxActionOpenGLContextAttached, effect.handle(), in.handle(),
                        nullptr) == kOfxStatOK);
  CHECK(hooked.dispatch(kOfxActionOpenGLContextDetached, effect.handle(), nullptr,
                        nullptr) == kOfxStatOK);
  CHECK(hooked.other.size() == 2);
  CHECK(hooked.other[0].action == kOfxActionOpenGLContextAttached);
  CHECK(hooked.other[0].handle == effect.handle());
  CHECK(hooked.other[0].inArgs == in.handle());
  CHECK(hooked.other[0].outArgs == nullptr);
  CHECK(hooked.other[1].action == kOfxActionOpenGLContextDetached);
  CHECK(hooked.other[1].handle == effect.handle());
  CHECK(hooked.other[1].inArgs == nullptr);
}

TEST_CASE(other_action_gets_an_action_of_the_hosts_own_untouched) {
  tests::Effect effect;
  Hooked hooked;
  hooked.setHost(effect.host.ofx());
  hooked.dispatch(kOfxActionLoad, nullptr, nullptr, nullptr);

  int notAnEffect = 0;
  host::PropertySet in;
  host::PropertySet out;
  CHECK(hooked.dispatch("com.example.HostAction", &notAnEffect, in.handle(),
                        out.handle()) == kOfxStatOK);
  CHECK(hooked.other.size() == 1);
  CHECK(hooked.other[0].action == "com.example.HostAction");
  CHECK(hooked.other[0].handle == &notAnEffect);
  CHECK(hooked.other[0].inArgs == in.handle());
  CHECK(hooked.other[0].outArgs == out.handle());

  // An action with a virtual of its own still goes there.
  CHECK(hooked.dispatch(kOfxImageEffectActionRender, effect.handle(), nullptr, nullptr) ==
        kOfxStatOK);
  CHECK(hooked.rendered);
  CHECK(hooked.other.size() == 1);
}

TEST_CASE(an_overlays_other_action_gets_an_action_of_the_hosts_own) {
  HookedOverlay overlay;
  int handle = 0;
  host::PropertySet in;
  CHECK(overlay.dispatch("com.example.OverlayAction", &handle, in.handle(), nullptr) ==
        kOfxStatOK);
  CHECK(overlay.other.size() == 1);
  CHECK(overlay.other[0].action == "com.example.OverlayAction");
  CHECK(overlay.other[0].handle == &handle);
  CHECK(overlay.other[0].inArgs == in.handle());
  CHECK(overlay.ran.empty());
}

// Every action in the metadata has a virtual in the effect or the overlay
// dispatcher, except the actions that go to otherAction() on purpose. An action
// added to the C headers fails this test until it gets a virtual or joins that
// list.
TEST_CASE(every_action_in_the_metadata_has_a_virtual_unless_listed_here) {
  const std::vector<std::string_view> toOtherAction = {kOfxActionOpenGLContextAttached,
                                                       kOfxActionOpenGLContextDetached};
  // An overlay with no suites throws before it looks at the handle.
  int suite = 0;
  openfx::SuiteContainer suites;
  suites.add("com.example.Suite", 1, &suite);
  for (const char* action : openfx::actions) {
    // The type of a custom parameter's interpolation function, not an action
    // that a main entry receives.
    if (std::string_view(action) == "CustomParamInterpFunc")
      continue;
    Hooked effect;
    HookedOverlay overlay;
    overlay.setSuites(suites);
    effect.dispatch(action, nullptr, nullptr, nullptr);
    overlay.dispatch(action, nullptr, nullptr, nullptr);
    const bool hasVirtual = effect.other.empty() || overlay.other.empty();
    const bool listed = std::find(toOtherAction.begin(), toOtherAction.end(),
                                  std::string_view(action)) != toOtherAction.end();
    if (hasVirtual == listed)
      testing::fail(__FILE__, __LINE__,
                    std::string(action) + (listed ? " is listed but has a virtual"
                                                  : " has no virtual and is not listed"));
  }
}

// ---------------------------------------------------------------------------
// Overlay wiring
// ---------------------------------------------------------------------------

TEST_CASE(an_overlay_without_suites_says_the_host_feature_is_missing) {
  tests::Effect effect;
  host::InteractDescriptor descriptor(effect.plugin, &HookedOverlay::mainEntry, true);
  HookedOverlay overlay;
  const tests::LogCapture log;
  CHECK(overlay.dispatch(kOfxActionDescribe, descriptor.handle(), nullptr, nullptr) ==
        kOfxStatErrMissingHostFeature);
  CHECK(overlay.ran.empty());
  CHECK(log.messages.find("setSuites") != std::string::npos);
}

TEST_CASE(an_overlay_object_of_its_own_works_once_given_suites) {
  tests::Effect effect;
  host::InteractDescriptor descriptor(effect.plugin, &HookedOverlay::mainEntry, true);
  HookedOverlay overlay;
  overlay.setSuites(suitesOnTheSpot());
  CHECK(overlay.dispatch(kOfxActionDescribe, descriptor.handle(), nullptr, nullptr) ==
        kOfxStatOK);
  CHECK(overlay.ran == std::vector<std::string>{"describe"});
}

// A plugin that puts mainEntry on its descriptor itself, rather than what
// entryPoint() returns, gives instance() the suites.
TEST_CASE(an_overlay_registered_by_its_main_entry_takes_suites_on_its_instance) {
  tests::Effect effect;
  OfxPluginEntryPoint* entry = &EntryOverlay::mainEntry;
  host::InteractDescriptor descriptor(effect.plugin, entry, true);
  CHECK(descriptor.describe() == kOfxStatErrMissingHostFeature);
  EntryOverlay::instance().setSuites(suitesOnTheSpot());
  CHECK(descriptor.describe() == kOfxStatOK);
  CHECK(EntryOverlay::instance().described == 1);
}

// ---------------------------------------------------------------------------
// Wrappers built from a container made on the spot
// ---------------------------------------------------------------------------
//
// Each wrapper here is built from a temporary container, which is gone by the
// next line, so whatever the wrapper does after that must go through suite
// pointers of its own.

TEST_CASE(an_effect_wrapper_outlives_the_container_it_was_built_from) {
  tests::Effect effect;
  plugin::ImageEffect descriptor(effect.handle(), suitesOnTheSpot());
  descriptor.defineClip(kOfxImageEffectOutputClipName);
  descriptor.params().defineDouble("scale").setDefaultValue<double>(2.0);
  CHECK(effect.contextDescriptor->clips().size() == 1);

  tests::Instance instance(*effect.contextDescriptor);
  plugin::ImageEffect wrapped(instance.handle(), suitesOnTheSpot());
  CHECK(wrapped.clip(kOfxImageEffectOutputClipName).handle() != nullptr);
  CHECK(wrapped.params().get<plugin::DoubleParam>("scale").getValue() == 2.0);
  CHECK(wrapped.imageMemory(64).data() != nullptr);
}

TEST_CASE(a_param_set_outlives_the_container_it_was_built_from) {
  tests::Effect effect;
  plugin::ParamSet params(effect.handle(), suitesOnTheSpot());
  params.defineDouble("scale").setDefaultValue<double>(3.0);

  tests::Instance instance(*effect.contextDescriptor);
  plugin::ParamSet onInstance(instance.handle(), suitesOnTheSpot());
  CHECK(onInstance.get<plugin::DoubleParam>("scale").getValue() == 3.0);
}

TEST_CASE(an_interact_outlives_the_container_it_was_built_from) {
  tests::Effect effect;
  tests::Instance instance(*effect.contextDescriptor);
  host::InteractDescriptor descriptor(effect.plugin, &HookedOverlay::mainEntry, true);
  host::InteractInstance overlay(descriptor, instance);
  plugin::Interact interact(overlay.handle(), suitesOnTheSpot());
  CHECK(interact.effectHandle() == instance.handle());
  CHECK(interact.effect().handle() == instance.handle());
}

// A plugin with its suites in globals needs no container at all.
TEST_CASE(the_wrappers_take_raw_suite_pointers_in_place_of_a_container) {
  tests::Effect effect;
  plugin::ImageEffect descriptor(effect.handle(), host::effectSuite(),
                                 host::PropertySet::suite(), host::paramSuite());
  descriptor.params().defineDouble("scale").setDefaultValue<double>(4.0);

  tests::Instance instance(*effect.contextDescriptor);
  plugin::ParamSet params(instance.handle(), host::effectSuite(), host::paramSuite(),
                          host::PropertySet::suite());
  plugin::DoubleParam scale(params.handle(), "scale", host::paramSuite(),
                            host::PropertySet::suite());
  CHECK(scale.getValue() == 4.0);

  // Without the parameter suite the effect is still wrapped; only params() fails.
  plugin::ImageEffect noParams(instance.handle(), host::effectSuite(),
                               host::PropertySet::suite());
  CHECK_THROWS_AS(noParams.params(), openfx::SuiteNotFoundException);
}

// ---------------------------------------------------------------------------
// fetchSuites
// ---------------------------------------------------------------------------

namespace {

// Stand-ins for the optional suites the test host lacks: fetching a suite only
// stores its pointer.
const OfxImageEffectOpenGLRenderSuiteV1 kOpenGLRenderSuite{};
const OfxOpenCLProgramSuiteV1 kOpenCLProgramSuite{};
const OfxParametricParameterSuiteV1 kParametricParameterSuite{};
const OfxDialogSuiteV1 kDialogSuite{};

// The test host with every suite the bindings know about.
struct FullHost : tests::Host {
  FullHost() {
    suites().add(kOfxInteractSuite, 1, host::interactSuite());
    suites().add(kOfxDrawSuite, 1, host::drawSuite());
    suites().add(kOfxOpenGLRenderSuite, 1, &kOpenGLRenderSuite);
    suites().add(kOfxOpenCLProgramSuite, 1, &kOpenCLProgramSuite);
    suites().add(kOfxParametricParameterSuite, 1, &kParametricParameterSuite);
    suites().add(kOfxDialogSuite, 1, &kDialogSuite);
  }
};

// A plugin binary with its own main entry, like a C plugin that is moving to the
// bindings one action at a time. The main entry fetches the suites itself in
// Load and hands only Describe to dispatch().
namespace handwritten {

class Labeller : public plugin::ImageEffectPlugin {
 protected:
  OfxStatus describe(plugin::ImageEffect& effect) override {
    effect.descriptor().setLabel("Hand-written");
    return kOfxStatOK;
  }
};

OfxHost* gHost = nullptr;
Labeller gPlugin;

void setHost(OfxHost* host) { gHost = host; }

OfxStatus mainEntry(const char* action, const void* handle, OfxPropertySetHandle inArgs,
                    OfxPropertySetHandle outArgs) {
  if (std::strcmp(action, kOfxActionLoad) == 0)
    return gPlugin.fetchSuites(gHost);
  if (std::strcmp(action, kOfxActionDescribe) == 0)
    return gPlugin.dispatch(action, handle, inArgs, outArgs);
  return kOfxStatReplyDefault;
}

}  // namespace handwritten

}  // namespace

TEST_CASE(fetch_suites_serves_a_hand_written_main_entry) {
  tests::Effect effect;
  OfxPlugin entry = {kOfxImageEffectPluginApi,
                     1,
                     "org.openeffects.tests.handwritten",
                     1,
                     0,
                     handwritten::setHost,
                     handwritten::mainEntry};
  entry.setHost(effect.host.ofx());
  CHECK(entry.mainEntry(kOfxActionLoad, nullptr, nullptr, nullptr) == kOfxStatOK);
  CHECK(entry.mainEntry(kOfxActionDescribe, effect.handle(), nullptr, nullptr) ==
        kOfxStatOK);
  CHECK(effect.contextDescriptor->props().getString(kOfxPropLabel) == "Hand-written");
}

TEST_CASE(fetch_suites_requires_the_property_effect_and_parameter_suites) {
  openfx::SuiteContainer suites;
  CHECK(plugin::ImageEffectPlugin::fetchSuites(nullptr, suites) ==
        kOfxStatErrMissingHostFeature);

  host::Host partial;
  partial.suites().add(kOfxPropertySuite, 1, host::PropertySet::suite());
  partial.suites().add(kOfxDialogSuite, 1, &kDialogSuite);
  CHECK(plugin::ImageEffectPlugin::fetchSuites(partial.ofx(), suites) ==
        kOfxStatErrMissingHostFeature);
  // What the host does have is fetched all the same.
  CHECK(suites.get<OfxPropertySuiteV1>() == host::PropertySet::suite());
  CHECK(suites.get<OfxDialogSuiteV1>() == &kDialogSuite);
  CHECK(!suites.has<OfxImageEffectSuiteV1>());
}

TEST_CASE(load_fetches_every_suite_the_host_offers) {
  FullHost full;
  Hooked hooked;
  hooked.setHost(full.ofx());
  CHECK(hooked.dispatch(kOfxActionLoad, nullptr, nullptr, nullptr) ==
        kOfxStatReplyDefault);
  const openfx::SuiteContainer& suites = hooked.suites();
  CHECK(suites.has<OfxPropertySuiteV1>());
  CHECK(suites.has<OfxImageEffectSuiteV1>());
  CHECK(suites.has<OfxParameterSuiteV1>());
  CHECK(suites.has<OfxMemorySuiteV1>());
  CHECK(suites.has<OfxMultiThreadSuiteV1>());
  CHECK(suites.has<OfxMessageSuiteV1>());
  CHECK(suites.has<OfxMessageSuiteV2>());
  CHECK(suites.has<OfxProgressSuiteV1>());
  CHECK(suites.has<OfxProgressSuiteV2>());
  CHECK(suites.has<OfxTimeLineSuiteV1>());
  CHECK(suites.has<OfxInteractSuiteV1>());
  CHECK(suites.has<OfxDrawSuiteV1>());
  CHECK(suites.get<OfxImageEffectOpenGLRenderSuiteV1>() == &kOpenGLRenderSuite);
  CHECK(suites.get<OfxOpenCLProgramSuiteV1>() == &kOpenCLProgramSuite);
  CHECK(suites.get<OfxParametricParameterSuiteV1>() == &kParametricParameterSuite);
  CHECK(suites.get<OfxDialogSuiteV1>() == &kDialogSuite);
}

// A suite of the host's own, which the headers know nothing about.
#define kOrgExampleWidgetSuite "OrgExampleWidgetSuite"
struct OrgExampleWidgetSuiteV2 {
  int (*widgetCount)();
};
OPENFX_DEFINE_SUITE(OrgExampleWidgetSuiteV2, kOrgExampleWidgetSuite, 2);

TEST_CASE(a_suite_the_headers_do_not_know_is_registered_by_its_own_macro) {
  static const OrgExampleWidgetSuiteV2 widgets = {[] { return 3; }};
  openfx::SuiteContainer suites;
  CHECK(!suites.has<OrgExampleWidgetSuiteV2>());
  CHECK(suites.get<OrgExampleWidgetSuiteV2>() == nullptr);

  // Version 1 is a different suite, so it is not found when asking for version 2.
  suites.add(kOrgExampleWidgetSuite, 1, &widgets);
  CHECK(!suites.has<OrgExampleWidgetSuiteV2>());

  suites.add(kOrgExampleWidgetSuite, 2, &widgets);
  CHECK(suites.has<OrgExampleWidgetSuiteV2>());
  CHECK(suites.get<OrgExampleWidgetSuiteV2>() == &widgets);
  CHECK(suites.get<const OrgExampleWidgetSuiteV2>()->widgetCount() == 3);
}

// ---------------------------------------------------------------------------
// Several plugins in one binary
// ---------------------------------------------------------------------------

namespace {

// Counts the Describe actions it is given.
class Counter : public plugin::ImageEffectPlugin {
 public:
  int described = 0;

 protected:
  OfxStatus describe(plugin::ImageEffect&) override {
    ++described;
    return kOfxStatOK;
  }
};

class FirstPlugin : public Counter {
 public:
  static constexpr const char* kIdentifier = "org.openeffects.tests.first";
};

class SecondPlugin : public Counter {
 public:
  static constexpr const char* kIdentifier = "org.openeffects.tests.second";
  static constexpr unsigned kVersionMajor = 2;
};

}  // namespace

TEST_CASE(plugin_entries_give_each_plugin_its_own_struct_and_instance) {
  using Entries = plugin::PluginEntries<FirstPlugin, SecondPlugin>;
  CHECK(Entries::numberOfPlugins() == 2);
  OfxPlugin* first = Entries::get(0);
  OfxPlugin* second = Entries::get(1);
  CHECK(first != nullptr);
  CHECK(second != nullptr);
  CHECK(Entries::get(2) == nullptr);
  CHECK(Entries::get(-1) == nullptr);
  CHECK(std::string(first->pluginIdentifier) == FirstPlugin::kIdentifier);
  CHECK(std::string(second->pluginIdentifier) == SecondPlugin::kIdentifier);
  CHECK(first->pluginVersionMajor == 1);
  CHECK(second->pluginVersionMajor == 2);
  CHECK(first->mainEntry != second->mainEntry);
  CHECK(first == plugin::PluginEntry<FirstPlugin>::get(0));

  tests::Effect effect;
  first->setHost(effect.host.ofx());
  second->setHost(effect.host.ofx());
  CHECK(first->mainEntry(kOfxActionLoad, nullptr, nullptr, nullptr) ==
        kOfxStatReplyDefault);
  CHECK(second->mainEntry(kOfxActionLoad, nullptr, nullptr, nullptr) ==
        kOfxStatReplyDefault);
  CHECK(second->mainEntry(kOfxActionDescribe, effect.handle(), nullptr, nullptr) ==
        kOfxStatOK);
  CHECK(plugin::PluginEntry<FirstPlugin>::plugin().described == 0);
  CHECK(plugin::PluginEntry<SecondPlugin>::plugin().described == 1);
  CHECK(first->mainEntry(kOfxActionDescribe, effect.handle(), nullptr, nullptr) ==
        kOfxStatOK);
  CHECK(plugin::PluginEntry<FirstPlugin>::plugin().described == 1);
  CHECK(plugin::PluginEntry<SecondPlugin>::plugin().described == 1);
}
