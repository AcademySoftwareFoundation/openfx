// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

// openfx::plugin::ImageEffectPlugin: which virtual each action reaches, what
// its typed arguments carry, what an exception becomes (there and in an
// overlay's InteractPlugin), and the OfxPlugin struct that PluginEntry builds.

#include <ofxCore.h>
#include <ofxImageEffect.h>
#include <openfx/host/ofxEffect.h>
#include <openfx/host/ofxInteract.h>
#include <openfx/host/ofxPropertySet.h>
#include <openfx/plugin/ofxInteract.h>
#include <openfx/plugin/ofxPluginBase.h>

#include <new>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "fixture.h"
#include "harness.h"
#include "log_capture.h"

namespace plugin = openfx::plugin;
namespace host = openfx::host;

namespace {

// A plugin that records which virtual ran and what it was handed.
class Recorder : public plugin::ImageEffectPlugin {
 public:
  static constexpr const char* kIdentifier = "org.openeffects.tests.recorder";

  std::vector<std::string> ran;
  std::string context;
  std::string changedName;
  double time = 0;
  OfxRectI renderWindow{0, 0, 0, 0};
  plugin::RenderDevice device;
  OfxImageEffectHandle lastHandle = nullptr;
  void* dialogUserData = nullptr;
  bool sawOutArgs = false;

  bool didRun(const std::string& action) const {
    return std::find(ran.begin(), ran.end(), action) != ran.end();
  }

 protected:
  OfxStatus load() override { return record("load"); }
  OfxStatus unload() override { return record("unload"); }
  OfxStatus describe(plugin::ImageEffect& effect) override {
    lastHandle = effect.handle();
    return record("describe");
  }
  OfxStatus describeInContext(plugin::ImageEffect&, std::string_view which) override {
    context = which;
    return record("describeInContext");
  }
  OfxStatus createInstance(plugin::ImageEffect&) override {
    return record("createInstance");
  }
  OfxStatus destroyInstance(plugin::ImageEffect&) override {
    return record("destroyInstance");
  }
  OfxStatus instanceChanged(plugin::ImageEffect&, plugin::ActionArgs& in) override {
    const auto args = in.as<plugin::propsets::ActionInstanceChanged_InArgs>();
    changedName = args.name();
    time = args.time();
    return record("instanceChanged");
  }
  OfxStatus beginInstanceChanged(plugin::ImageEffect&, plugin::ActionArgs&) override {
    return record("beginInstanceChanged");
  }
  OfxStatus endInstanceChanged(plugin::ImageEffect&, plugin::ActionArgs&) override {
    return record("endInstanceChanged");
  }
  OfxStatus purgeCaches(plugin::ImageEffect&) override { return record("purgeCaches"); }
  OfxStatus syncPrivateData(plugin::ImageEffect&) override {
    return record("syncPrivateData");
  }
  OfxStatus beginInstanceEdit(plugin::ImageEffect&) override {
    return record("beginInstanceEdit");
  }
  OfxStatus endInstanceEdit(plugin::ImageEffect&) override {
    return record("endInstanceEdit");
  }
  OfxStatus getRegionOfDefinition(plugin::ImageEffect&, plugin::ActionArgs& in,
                                  plugin::ActionArgs& out) override {
    time =
        in.as<plugin::propsets::ImageEffectActionGetRegionOfDefinition_InArgs>().time();
    sawOutArgs = !out.empty();
    return record("getRegionOfDefinition");
  }
  OfxStatus getRegionsOfInterest(plugin::ImageEffect&, plugin::ActionArgs&,
                                 plugin::ActionArgs&) override {
    return record("getRegionsOfInterest");
  }
  OfxStatus getFramesNeeded(plugin::ImageEffect&, plugin::ActionArgs&,
                            plugin::ActionArgs&) override {
    return record("getFramesNeeded");
  }
  OfxStatus getClipPreferences(plugin::ImageEffect&, plugin::ActionArgs& out) override {
    sawOutArgs = !out.empty();
    return record("getClipPreferences");
  }
  OfxStatus isIdentity(plugin::ImageEffect&, plugin::ActionArgs&,
                       plugin::ActionArgs&) override {
    return record("isIdentity");
  }
  OfxStatus render(plugin::ImageEffect& effect, plugin::ActionArgs& in) override {
    const auto args = in.as<plugin::propsets::ImageEffectActionRender_InArgs>();
    time = args.time();
    renderWindow = args.renderWindow();
    device = plugin::renderDevice(in);
    lastHandle = effect.handle();
    return record("render");
  }
  OfxStatus beginSequenceRender(plugin::ImageEffect&, plugin::ActionArgs&) override {
    return record("beginSequenceRender");
  }
  OfxStatus endSequenceRender(plugin::ImageEffect&, plugin::ActionArgs&) override {
    return record("endSequenceRender");
  }
  OfxStatus getTimeDomain(plugin::ImageEffect&, plugin::ActionArgs&) override {
    return record("getTimeDomain");
  }
  OfxStatus getOutputColourspace(plugin::ImageEffect&, plugin::ActionArgs&,
                                 plugin::ActionArgs&) override {
    return record("getOutputColourspace");
  }
  OfxStatus dialog(void* userData) override {
    dialogUserData = userData;
    return record("dialog");
  }

 private:
  OfxStatus record(const char* action) {
    ran.emplace_back(action);
    return kOfxStatOK;
  }
};

// A plugin whose render throws, to show what a thrown exception becomes.
class Thrower : public plugin::ImageEffectPlugin {
 public:
  static constexpr const char* kIdentifier = "org.openeffects.tests.thrower";
  enum class What { OfxError, Memory, Standard, Other };
  What what = What::OfxError;

  static void raise(What kind) {
    switch (kind) {
      case What::OfxError:
        throw openfx::OfxException(kOfxStatErrImageFormat, "render");
      case What::Memory:
        throw std::bad_alloc();
      case What::Standard:
        throw std::runtime_error("render");
      case What::Other:
        // Deliberately not a std::exception: dispatch has a catch-all too.
        // NOLINTNEXTLINE(bugprone-std-exception-baseclass)
        throw 42;
    }
  }

 protected:
  OfxStatus render(plugin::ImageEffect&, plugin::ActionArgs&) override {
    raise(what);
    return kOfxStatOK;
  }
};

// An overlay whose Describe action throws, as Thrower's render does.
class ThrowingOverlay : public plugin::InteractPlugin<ThrowingOverlay> {
 public:
  Thrower::What what = Thrower::What::OfxError;

 protected:
  OfxStatus describe(plugin::Interact&) override {
    Thrower::raise(what);
    return kOfxStatOK;
  }
};

// A plugin that reads another string before it looks at its context. A host
// with the next-call lifetime may end the host's own context string at that
// read.
class ContextReader : public plugin::ImageEffectPlugin {
 public:
  static constexpr const char* kIdentifier = "org.openeffects.tests.contextreader";
  bool contextExpired = true;

 protected:
  OfxStatus describeInContext(plugin::ImageEffect& effect,
                              std::string_view context) override {
    (void)effect.props().get<openfx::PropId::OfxPropType>();
    contextExpired = host::Strings::expired(context.data());
    return kOfxStatOK;
  }
};

// A plugin that overrides nothing at all.
class Silent : public plugin::ImageEffectPlugin {
 public:
  static constexpr const char* kIdentifier = "org.openeffects.tests.silent";
};

// The plugin's image effect suite with a counter around getPropertySet, which
// is the call that turns an action's handle into an effect. Installing it in
// the plugin needs no undoing, because the suite forwards every call and
// outlives the plugin it was installed in.
struct PropertySetSpy {
  explicit PropertySetSpy(plugin::ImageEffectPlugin& plugin) {
    real = plugin.suites().get<OfxImageEffectSuiteV1>();
    spy = *real;
    spy.getPropertySet = count;
    calls = 0;
    CHECK(tests::refetchWithEffectSuite(plugin, &spy) == kOfxStatOK);
    CHECK(plugin.suites().get<OfxImageEffectSuiteV1>() == &spy);
  }

  static OfxStatus count(OfxImageEffectHandle effect, OfxPropertySetHandle* out) {
    ++calls;
    return real->getPropertySet(effect, out);
  }

  static inline int calls = 0;
  static inline const OfxImageEffectSuiteV1* real = nullptr;
  static inline OfxImageEffectSuiteV1 spy{};
};

// A plugin loaded against the test host, ready to be handed actions.
template <class PluginT>
struct Loaded {
  Loaded() {
    plugin.setHost(effect.host.ofx());
    loadStatus = plugin.dispatch(kOfxActionLoad, nullptr, nullptr, nullptr);
  }

  OfxStatus act(const char* action, host::PropertySet* in = nullptr,
                host::PropertySet* out = nullptr) {
    return plugin.dispatch(action, effect.handle(), in ? in->handle() : nullptr,
                           out ? out->handle() : nullptr);
  }

  tests::Effect effect;
  PluginT plugin;
  OfxStatus loadStatus = kOfxStatFailed;
};

}  // namespace

TEST_CASE(dispatch_fetches_the_suites_on_load) {
  Loaded<Recorder> loaded;
  CHECK(loaded.loadStatus == kOfxStatOK);
  CHECK(loaded.plugin.didRun("load"));
  CHECK(loaded.plugin.host() == loaded.effect.host.ofx());
  CHECK(loaded.plugin.suites().has<OfxPropertySuiteV1>());
  CHECK(loaded.plugin.suites().has<OfxImageEffectSuiteV1>());
  CHECK(loaded.plugin.suites().has<OfxParameterSuiteV1>());
  CHECK(loaded.plugin.suites().has<OfxTimeLineSuiteV1>());
  CHECK(loaded.plugin.dispatch(kOfxActionUnload, nullptr, nullptr, nullptr) ==
        kOfxStatOK);
  CHECK(loaded.plugin.didRun("unload"));
}

TEST_CASE(host_props_reads_the_hosts_own_properties) {
  Recorder unloaded;
  CHECK_THROWS_AS(unloaded.hostProps(), openfx::OfxException);

  Loaded<Recorder> loaded;
  const host::PropertySet* hostProps =
      host::PropertySet::from(loaded.effect.host.ofx()->host);
  CHECK(loaded.plugin.hostProps().supportsTiles() ==
        (hostProps->getInt(kOfxImageEffectPropSupportsTiles) != 0));
  CHECK(loaded.plugin.hostProps().name() == hostProps->getString(kOfxPropName));
}

TEST_CASE(dispatch_without_the_suites_it_needs_fails_to_load) {
  Recorder plugin;
  CHECK(plugin.dispatch(kOfxActionLoad, nullptr, nullptr, nullptr) ==
        kOfxStatErrMissingHostFeature);  // no host at all
  CHECK(!plugin.didRun("load"));

  host::Host bare;  // a host with no suites to offer
  plugin.setHost(bare.ofx());
  CHECK(plugin.dispatch(kOfxActionLoad, nullptr, nullptr, nullptr) ==
        kOfxStatErrMissingHostFeature);
  CHECK(!plugin.didRun("load"));
}

TEST_CASE(dispatch_reaches_the_describe_actions) {
  Loaded<Recorder> loaded;
  CHECK(loaded.act(kOfxActionDescribe) == kOfxStatOK);
  CHECK(loaded.plugin.didRun("describe"));
  CHECK(loaded.plugin.lastHandle == loaded.effect.handle());

  host::PropertySet in =
      host::PropertySet::forAction(kOfxImageEffectActionDescribeInContext, "inArgs");
  in.set(kOfxImageEffectPropContext, 0, kOfxImageEffectContextGeneral);
  CHECK(loaded.act(kOfxImageEffectActionDescribeInContext, &in) == kOfxStatOK);
  CHECK(loaded.plugin.context == kOfxImageEffectContextGeneral);
}

TEST_CASE(describe_in_context_gets_a_context_that_outlasts_the_plugins_calls) {
  Loaded<ContextReader> loaded;
  host::PropertySet in =
      host::PropertySet::forAction(kOfxImageEffectActionDescribeInContext, "inArgs");
  in.set(kOfxImageEffectPropContext, 0, kOfxImageEffectContextFilter);
  tests::Lifetime lifetime(host::StringLifetime::NextCall);
  CHECK(loaded.act(kOfxImageEffectActionDescribeInContext, &in) == kOfxStatOK);
  CHECK(!loaded.plugin.contextExpired);
}

TEST_CASE(dispatch_reaches_the_instance_lifecycle_actions) {
  Loaded<Recorder> loaded;
  CHECK(loaded.act(kOfxActionCreateInstance) == kOfxStatOK);
  CHECK(loaded.act(kOfxActionDestroyInstance) == kOfxStatOK);
  CHECK(loaded.act(kOfxActionPurgeCaches) == kOfxStatOK);
  CHECK(loaded.act(kOfxActionSyncPrivateData) == kOfxStatOK);
  CHECK(loaded.act(kOfxActionBeginInstanceEdit) == kOfxStatOK);
  CHECK(loaded.act(kOfxActionEndInstanceEdit) == kOfxStatOK);
  CHECK(loaded.plugin.didRun("createInstance"));
  CHECK(loaded.plugin.didRun("destroyInstance"));
  CHECK(loaded.plugin.didRun("purgeCaches"));
  CHECK(loaded.plugin.didRun("syncPrivateData"));
  CHECK(loaded.plugin.didRun("beginInstanceEdit"));
  CHECK(loaded.plugin.didRun("endInstanceEdit"));
}

TEST_CASE(dispatch_reaches_the_instance_changed_actions_with_their_arguments) {
  Loaded<Recorder> loaded;
  host::PropertySet in =
      host::PropertySet::forAction(kOfxActionInstanceChanged, "inArgs");
  host::propsets::ActionInstanceChanged_InArgs args(in.handle(),
                                                    host::PropertySet::suite());
  args.setType(kOfxTypeParameter)
      .setName("scale")
      .setChangeReason(kOfxChangeUserEdited)
      .setTime(5.0)
      .setRenderScale({1.0, 1.0});
  CHECK(loaded.act(kOfxActionInstanceChanged, &in) == kOfxStatOK);
  CHECK(loaded.plugin.changedName == "scale");
  CHECK(loaded.plugin.time == 5.0);

  host::PropertySet begin =
      host::PropertySet::forAction(kOfxActionBeginInstanceChanged, "inArgs");
  begin.set(kOfxPropChangeReason, 0, kOfxChangeUserEdited);
  CHECK(loaded.act(kOfxActionBeginInstanceChanged, &begin) == kOfxStatOK);
  CHECK(loaded.act(kOfxActionEndInstanceChanged, &begin) == kOfxStatOK);
  CHECK(loaded.plugin.didRun("beginInstanceChanged"));
  CHECK(loaded.plugin.didRun("endInstanceChanged"));
}

TEST_CASE(dispatch_reaches_render_with_its_typed_arguments) {
  Loaded<Recorder> loaded;
  host::PropertySet in =
      host::PropertySet::forAction(kOfxImageEffectActionRender, "inArgs");
  host::propsets::ImageEffectActionRender_InArgs args(in.handle(),
                                                      host::PropertySet::suite());
  args.setTime(7.0).setRenderWindow({0, 0, 16, 8}).setRenderScale({1.0, 1.0});
  CHECK(loaded.act(kOfxImageEffectActionRender, &in) == kOfxStatOK);
  CHECK(loaded.plugin.didRun("render"));
  CHECK(loaded.plugin.time == 7.0);
  CHECK(loaded.plugin.renderWindow.x2 == 16);
  CHECK(loaded.plugin.renderWindow.y2 == 8);
  CHECK(loaded.plugin.lastHandle == loaded.effect.handle());

  CHECK(loaded.act(kOfxImageEffectActionBeginSequenceRender, &in) == kOfxStatOK);
  CHECK(loaded.act(kOfxImageEffectActionEndSequenceRender, &in) == kOfxStatOK);
  CHECK(loaded.plugin.didRun("beginSequenceRender"));
  CHECK(loaded.plugin.didRun("endSequenceRender"));
}

TEST_CASE(render_device_gives_the_api_the_host_enabled_and_its_queue) {
  using Api = plugin::RenderDevice::Api;
  Loaded<Recorder> loaded;
  int queue = 0;
  const auto renderOn = [&](host::PropertySet in) {
    in.set(kOfxPropTime, 0, 0.0);
    for (int i = 0; i < 4; ++i) in.set(kOfxImageEffectPropRenderWindow, i, i < 2 ? 0 : 8);
    CHECK(loaded.act(kOfxImageEffectActionRender, &in) == kOfxStatOK);
    return loaded.plugin.device;
  };
  const auto enabled = [&](const char* api, const char* queueProp) {
    host::PropertySet in =
        host::PropertySet::forAction(kOfxImageEffectActionRender, "inArgs");
    in.set(api, 0, 1);
    if (queueProp)
      in.set(queueProp, 0, static_cast<void*>(&queue));
    return renderOn(in);
  };

  // A host from before GPU render sets none of the properties.
  CHECK(renderOn(host::PropertySet()).api == Api::Cpu);
  CHECK(
      renderOn(host::PropertySet::forAction(kOfxImageEffectActionRender, "inArgs")).api ==
      Api::Cpu);
  const plugin::RenderDevice metal =
      enabled(kOfxImageEffectPropMetalEnabled, kOfxImageEffectPropMetalCommandQueue);
  CHECK(metal.api == Api::Metal);
  CHECK(metal.queue == &queue);
  const plugin::RenderDevice cuda =
      enabled(kOfxImageEffectPropCudaEnabled, kOfxImageEffectPropCudaStream);
  CHECK(cuda.api == Api::Cuda);
  CHECK(cuda.queue == &queue);
  CHECK(enabled(kOfxImageEffectPropCudaEnabled, nullptr).queue == nullptr);
  const plugin::RenderDevice openCL =
      enabled(kOfxImageEffectPropOpenCLEnabled, kOfxImageEffectPropOpenCLCommandQueue);
  CHECK(openCL.api == Api::OpenCL);
  CHECK(openCL.queue == &queue);
  CHECK(enabled(kOfxImageEffectPropOpenGLEnabled, nullptr).api == Api::OpenGL);
}

TEST_CASE(dispatch_reaches_the_actions_that_answer_in_out_args) {
  Loaded<Recorder> loaded;
  host::PropertySet in =
      host::PropertySet::forAction(kOfxImageEffectActionGetRegionOfDefinition, "inArgs");
  in.set(kOfxPropTime, 0, 2.0);
  host::PropertySet out =
      host::PropertySet::forAction(kOfxImageEffectActionGetRegionOfDefinition, "outArgs");
  CHECK(loaded.act(kOfxImageEffectActionGetRegionOfDefinition, &in, &out) == kOfxStatOK);
  CHECK(loaded.plugin.time == 2.0);
  CHECK(loaded.plugin.sawOutArgs);

  CHECK(loaded.act(kOfxImageEffectActionGetRegionsOfInterest, &in, &out) == kOfxStatOK);
  CHECK(loaded.act(kOfxImageEffectActionGetFramesNeeded, &in, &out) == kOfxStatOK);
  CHECK(loaded.act(kOfxImageEffectActionGetClipPreferences, nullptr, &out) == kOfxStatOK);
  CHECK(loaded.act(kOfxImageEffectActionIsIdentity, &in, &out) == kOfxStatOK);
  CHECK(loaded.act(kOfxImageEffectActionGetTimeDomain, nullptr, &out) == kOfxStatOK);
  CHECK(loaded.act(kOfxImageEffectActionGetOutputColourspace, &in, &out) == kOfxStatOK);
  CHECK(loaded.plugin.didRun("getRegionsOfInterest"));
  CHECK(loaded.plugin.didRun("getFramesNeeded"));
  CHECK(loaded.plugin.didRun("getClipPreferences"));
  CHECK(loaded.plugin.didRun("isIdentity"));
  CHECK(loaded.plugin.didRun("getTimeDomain"));
  CHECK(loaded.plugin.didRun("getOutputColourspace"));
}

TEST_CASE(dispatch_declines_an_action_it_does_not_know) {
  Loaded<Recorder> loaded;
  CHECK(loaded.act("OfxActionSomethingNewer") == kOfxStatReplyDefault);
  // An action about no effect at all is not this plugin's business either.
  CHECK(loaded.plugin.dispatch("OfxInteractActionDraw", nullptr, nullptr, nullptr) ==
        kOfxStatReplyDefault);
  CHECK(loaded.plugin.ran.size() == 1);  // only the load
}

TEST_CASE(dispatch_hands_the_dialog_action_its_user_data) {
  Loaded<Recorder> loaded;
  PropertySetSpy spy(loaded.plugin);
  int userData = 0;
  CHECK(loaded.plugin.dispatch(kOfxActionDialog, &userData, nullptr, nullptr) ==
        kOfxStatOK);
  CHECK(loaded.plugin.didRun("dialog"));
  CHECK(loaded.plugin.dialogUserData == &userData);
  // The handle is what the plugin passed to RequestDialog, not an effect, so
  // the handle must never have been offered to the host as an effect.
  CHECK(PropertySetSpy::calls == 0);
}

TEST_CASE(dispatch_leaves_an_unknown_actions_handle_alone) {
  Loaded<Recorder> loaded;
  PropertySetSpy spy(loaded.plugin);
  // An action added to OpenFX after this code was written may pass anything as
  // its handle, so nothing may be done with that handle.
  int notAnEffect = 0;
  CHECK(loaded.plugin.dispatch("OfxActionSomethingNewer", &notAnEffect, nullptr,
                               nullptr) == kOfxStatReplyDefault);
  CHECK(loaded.plugin.ran.size() == 1);  // only the load
  CHECK(PropertySetSpy::calls == 0);
}

TEST_CASE(a_plugin_that_implements_nothing_declines_every_action) {
  Loaded<Silent> loaded;
  CHECK(loaded.loadStatus == kOfxStatReplyDefault);
  CHECK(loaded.act(kOfxActionDescribe) == kOfxStatReplyDefault);
  CHECK(loaded.act(kOfxImageEffectActionRender) == kOfxStatReplyDefault);
  CHECK(loaded.plugin.dispatch(kOfxActionUnload, nullptr, nullptr, nullptr) ==
        kOfxStatReplyDefault);
}

// An OfxException keeps its code, and an allocation failure becomes
// kOfxStatErrMemory. Anything else becomes the generic kOfxStatFailed, not
// kOfxStatErrUnknown, which is the status for an unknown object.
TEST_CASE(dispatch_turns_an_exception_into_a_status) {
  Loaded<Thrower> loaded;
  loaded.plugin.what = Thrower::What::OfxError;
  CHECK(loaded.act(kOfxImageEffectActionRender) == kOfxStatErrImageFormat);
  loaded.plugin.what = Thrower::What::Memory;
  CHECK(loaded.act(kOfxImageEffectActionRender) == kOfxStatErrMemory);
  loaded.plugin.what = Thrower::What::Standard;
  CHECK(loaded.act(kOfxImageEffectActionRender) == kOfxStatFailed);
  loaded.plugin.what = Thrower::What::Other;
  CHECK(loaded.act(kOfxImageEffectActionRender) == kOfxStatFailed);
}

TEST_CASE(an_overlays_dispatch_turns_an_exception_into_a_status) {
  tests::Effect effect;
  host::InteractDescriptor descriptor(effect.plugin, &ThrowingOverlay::mainEntry, true);
  ThrowingOverlay overlay;
  openfx::SuiteContainer suites = effect.suites;
  suites.add(kOfxInteractSuite, 1, host::interactSuite());
  overlay.setSuites(suites);
  auto describe = [&] {
    return overlay.dispatch(kOfxActionDescribe, descriptor.handle(), nullptr, nullptr);
  };
  overlay.what = Thrower::What::OfxError;
  CHECK(describe() == kOfxStatErrImageFormat);
  overlay.what = Thrower::What::Memory;
  CHECK(describe() == kOfxStatErrMemory);
  overlay.what = Thrower::What::Standard;
  CHECK(describe() == kOfxStatFailed);
  overlay.what = Thrower::What::Other;
  CHECK(describe() == kOfxStatFailed);
}

// For debugging in a host, the log at debug level shows each action the
// plugin was sent and the status it returned, including after a throw.
TEST_CASE(dispatch_traces_each_action_and_its_status_at_debug_level) {
  Loaded<Thrower> loaded;
  {
    const tests::LogCapture log(openfx::Logger::Level::Info);
    loaded.act(kOfxActionDescribe);
    CHECK(log.messages.empty());
  }
  const tests::LogCapture log(openfx::Logger::Level::Debug);
  loaded.act(kOfxActionDescribe);
  CHECK(log.messages.find(
            "OfxActionDescribe ...\nOfxActionDescribe -> kOfxStatReplyDefault\n") !=
        std::string::npos);
  loaded.plugin.what = Thrower::What::Standard;
  loaded.act(kOfxImageEffectActionRender);
  CHECK(log.messages.find("OfxImageEffectActionRender -> kOfxStatFailed\n") !=
        std::string::npos);

  tests::Effect effect;
  host::InteractDescriptor descriptor(effect.plugin, &ThrowingOverlay::mainEntry, true);
  ThrowingOverlay overlay;
  openfx::SuiteContainer suites = effect.suites;
  suites.add(kOfxInteractSuite, 1, host::interactSuite());
  overlay.setSuites(suites);
  overlay.dispatch(kOfxActionDescribe, descriptor.handle(), nullptr, nullptr);
  CHECK(log.messages.find("interact OfxActionDescribe -> kOfxStatErrImageFormat\n") !=
        std::string::npos);
}

TEST_CASE(plugin_entry_builds_the_ofx_plugin_struct) {
  using Entry = plugin::PluginEntry<Recorder>;
  CHECK(Entry::numberOfPlugins() == 1);
  OfxPlugin* descriptor = Entry::get(0);
  CHECK(descriptor != nullptr);
  CHECK(std::string(descriptor->pluginApi) == kOfxImageEffectPluginApi);
  CHECK(descriptor->apiVersion == 1);
  CHECK(std::string(descriptor->pluginIdentifier) == Recorder::kIdentifier);
  CHECK(descriptor->pluginVersionMajor == plugin::ImageEffectPlugin::kVersionMajor);
  CHECK(descriptor->pluginVersionMinor == plugin::ImageEffectPlugin::kVersionMinor);
  CHECK(descriptor->setHost != nullptr);
  CHECK(descriptor->mainEntry != nullptr);
  CHECK(Entry::get(1) == nullptr);
  CHECK(Entry::get(0) == descriptor);  // the same struct every time
  // Each plugin class brings its own identifier.
  CHECK(std::string(plugin::PluginEntry<Silent>::get(0)->pluginIdentifier) ==
        Silent::kIdentifier);
  CHECK(std::string(plugin::PluginEntry<Thrower>::get(0)->pluginIdentifier) ==
        Thrower::kIdentifier);
}

TEST_CASE(plugin_entry_drives_the_one_plugin_it_holds) {
  tests::Effect effect;
  using Entry = plugin::PluginEntry<Recorder>;
  OfxPlugin* descriptor = Entry::get(0);
  descriptor->setHost(effect.host.ofx());
  CHECK(Entry::plugin().host() == effect.host.ofx());
  CHECK(descriptor->mainEntry(kOfxActionLoad, nullptr, nullptr, nullptr) == kOfxStatOK);
  CHECK(descriptor->mainEntry(kOfxActionDescribe, effect.handle(), nullptr, nullptr) ==
        kOfxStatOK);
  CHECK(Entry::plugin().didRun("describe"));
  CHECK(descriptor->mainEntry("OfxActionSomethingNewer", nullptr, nullptr, nullptr) ==
        kOfxStatReplyDefault);
}

namespace {

// An effect's state, which counts the states alive and records the effect it
// was made for.
struct Counted {
  explicit Counted(plugin::ImageEffect& effect) : effect(effect.handle()) { ++alive; }
  ~Counted() { --alive; }
  Counted(const Counted&) = delete;
  Counted& operator=(const Counted&) = delete;

  OfxImageEffectHandle effect;
  int renders = 0;
  static inline int alive = 0;
};

class Stateful : public plugin::ImageEffectPluginWithState<Counted> {
 public:
  OfxStatus createStatus = kOfxStatOK;
  OfxStatus describeState = kOfxStatOK;

 protected:
  OfxStatus describe(plugin::ImageEffect& effect) override {
    try {
      (void)state(effect);
    } catch (const openfx::OfxException& e) {
      describeState = e.code();
    }
    return kOfxStatOK;
  }
  OfxStatus createInstance(plugin::ImageEffect& effect) override {
    CHECK(state(effect).effect == effect.handle());
    return createStatus;
  }
  OfxStatus render(plugin::ImageEffect& effect, plugin::ActionArgs&) override {
    ++state(effect).renders;
    return kOfxStatOK;
  }
};

}  // namespace

TEST_CASE(each_effect_instance_keeps_its_own_state) {
  Loaded<Stateful> loaded;
  CHECK(loaded.act(kOfxActionDescribe) == kOfxStatOK);
  CHECK(loaded.plugin.describeState == kOfxStatErrBadHandle);  // a descriptor has none

  tests::Instance a(*loaded.effect.contextDescriptor);
  tests::Instance b(*loaded.effect.contextDescriptor);
  const auto act = [&](const char* action, tests::Instance& instance) {
    return loaded.plugin.dispatch(action, instance.handle(), nullptr, nullptr);
  };
  CHECK(act(kOfxActionCreateInstance, a) == kOfxStatOK);
  CHECK(act(kOfxActionCreateInstance, b) == kOfxStatOK);
  CHECK(Counted::alive == 2);
  CHECK(act(kOfxImageEffectActionRender, a) == kOfxStatOK);
  CHECK(act(kOfxImageEffectActionRender, a) == kOfxStatOK);
  CHECK(act(kOfxImageEffectActionRender, b) == kOfxStatOK);
  const plugin::ImageEffect wrappedA(a.handle(), loaded.plugin.suites());
  const plugin::ImageEffect wrappedB(b.handle(), loaded.plugin.suites());
  CHECK(Stateful::state(wrappedA).renders == 2);
  CHECK(Stateful::state(wrappedB).renders == 1);

  CHECK(act(kOfxActionDestroyInstance, a) == kOfxStatReplyDefault);
  CHECK(Counted::alive == 1);
  CHECK(wrappedA.instance().soft().instanceData() == nullptr);
  CHECK(act(kOfxActionDestroyInstance, b) == kOfxStatReplyDefault);
  CHECK(Counted::alive == 0);

  // An instance that fails to be created keeps no state.
  loaded.plugin.createStatus = kOfxStatErrMemory;
  CHECK(act(kOfxActionCreateInstance, a) == kOfxStatErrMemory);
  CHECK(Counted::alive == 0);
  CHECK(wrappedA.instance().soft().instanceData() == nullptr);
}

namespace {

// A plugin that implements the InstanceChanged hooks, not the action, and
// records what each was given. Each hook makes a suite call that returns a
// string before it uses the name, as a hook that reads the reason does.
class ChangeWatcher : public plugin::ImageEffectPlugin {
 public:
  std::vector<std::string> changes;

 protected:
  using InArgs = plugin::propsets::ActionInstanceChanged_InArgs;
  OfxStatus changedParam(plugin::ImageEffect&, const std::string& name,
                         const InArgs& in) override {
    return record("param", name, in);
  }
  OfxStatus changedClip(plugin::ImageEffect&, const std::string& name,
                        const InArgs& in) override {
    return record("clip", name, in);
  }

 private:
  OfxStatus record(const char* what, const std::string& name, const InArgs& in) {
    const std::string reason(in.changeReason());
    const bool known = in.changeReasonEnum().has_value();
    changes.push_back(std::string(what) + " " + name + " " + reason +
                      (known ? "" : " (unknown)") + " " +
                      std::to_string(static_cast<int>(in.time())) + " " +
                      std::to_string(in.renderScale().x));
    return kOfxStatOK;
  }
};

}  // namespace

TEST_CASE(instance_changed_reaches_the_hook_for_a_parameter_or_a_clip) {
  // Each string the host returns ends at the plugin's next suite call that
  // returns a string, so the name must be copied before the type is read.
  const tests::Lifetime lifetime(host::StringLifetime::NextCall);
  Loaded<ChangeWatcher> loaded;
  const auto change = [&](const char* type, const char* name, const char* reason) {
    host::PropertySet in =
        host::PropertySet::forAction(kOfxActionInstanceChanged, "inArgs");
    host::propsets::ActionInstanceChanged_InArgs(in.handle(), host::PropertySet::suite())
        .setType(type)
        .setName(name)
        .setChangeReason(reason)
        .setTime(3.0)
        .setRenderScale({0.5, 0.5});
    return loaded.act(kOfxActionInstanceChanged, &in);
  };
  CHECK(change(kOfxTypeParameter, "gain", kOfxChangeUserEdited) == kOfxStatOK);
  CHECK(change(kOfxTypeClip, "Source", kOfxChangePluginEdited) == kOfxStatOK);
  CHECK(change(kOfxTypeParameter, "gain", kOfxChangeTime) == kOfxStatOK);
  CHECK(change("OfxTypeSomethingElse", "x", kOfxChangeUserEdited) ==
        kOfxStatReplyDefault);
  CHECK(change(kOfxTypeParameter, "gain", "MyHostReason") == kOfxStatOK);
  const std::vector<std::string> expected = {
      "param gain OfxChangeUserEdited 3 0.500000",
      "clip Source OfxChangePluginEdited 3 0.500000",
      "param gain OfxChangeTime 3 0.500000",
      "param gain MyHostReason (unknown) 3 0.500000"};
  CHECK(loaded.plugin.changes == expected);
}

TEST_CASE(a_plugin_without_hooks_declines_instance_changed) {
  Loaded<Silent> loaded;
  host::PropertySet in =
      host::PropertySet::forAction(kOfxActionInstanceChanged, "inArgs");
  host::propsets::ActionInstanceChanged_InArgs(in.handle(), host::PropertySet::suite())
      .setType(kOfxTypeParameter)
      .setName("gain")
      .setChangeReason(kOfxChangeUserEdited)
      .setTime(0.0)
      .setRenderScale({1.0, 1.0});
  CHECK(loaded.act(kOfxActionInstanceChanged, &in) == kOfxStatReplyDefault);
}
