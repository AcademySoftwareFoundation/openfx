// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

// Overlay interacts from both sides: openfx::plugin::InteractPlugin and
// Interact, driven by openfx::host::InteractDescriptor and InteractInstance.
// Which virtual each action reaches and what it is given, and the requests an
// overlay makes of its host through the interact suite.

#include <ofxCore.h>
#include <ofxImageEffect.h>
#include <ofxInteract.h>
#include <ofxKeySyms.h>
#include <openfx/host/ofxInteract.h>
#include <openfx/host/ofxPropertySet.h>
#include <openfx/ofxExceptions.h>
#include <openfx/plugin/ofxInteract.h>

#include <array>
#include <stdexcept>
#include <string>
#include <vector>

#include "fixture.h"
#include "harness.h"
#include "log_capture.h"

namespace host = openfx::host;
namespace plugin = openfx::plugin;
namespace propsets = openfx::plugin::propsets;

namespace {

// The status in the OfxException that f throws, or kOfxStatOK if f returns.
template <class F>
OfxStatus thrownStatus(F&& f) {
  try {
    f();
  } catch (const openfx::OfxException& e) {
    return e.code();
  }
  return kOfxStatOK;
}

// An overlay that records each action and what the action carried. Its pen
// actions also ask the host to redraw, and its key actions to swap buffers.
class Recorder : public plugin::InteractPlugin<Recorder> {
 public:
  std::vector<std::string> ran;
  OfxPointD penPosition{};
  OfxPointI penViewportPosition{};
  double penPressure = -1;
  int keySym = 0;
  std::string keyString;
  OfxImageEffectHandle describedEffect = nullptr;
  OfxImageEffectHandle effect = nullptr;
  OfxImageEffectHandle effectViaWrapper = nullptr;
  void* instanceData = nullptr;
  const void* otherHandle = nullptr;
  int state = 0;  // the overlay's per-instance data

 protected:
  OfxStatus describe(plugin::Interact& interact) override {
    describedEffect = interact.effectHandle();
    return record("describe");
  }
  OfxStatus createInstance(plugin::Interact& interact) override {
    interact.slaveToParam("centre");
    interact.slaveToParams({"radius", "colour"});
    interact.setInstanceData(&state);
    return record("createInstance");
  }
  OfxStatus destroyInstance(plugin::Interact&) override {
    return record("destroyInstance");
  }
  OfxStatus penDown(plugin::Interact& interact, plugin::ActionArgs& in) override {
    return pen<propsets::InteractActionPenDown_InArgs>("penDown", interact, in);
  }
  OfxStatus penMotion(plugin::Interact& interact, plugin::ActionArgs& in) override {
    return pen<propsets::InteractActionPenMotion_InArgs>("penMotion", interact, in);
  }
  OfxStatus penUp(plugin::Interact& interact, plugin::ActionArgs& in) override {
    return pen<propsets::InteractActionPenUp_InArgs>("penUp", interact, in);
  }
  OfxStatus keyDown(plugin::Interact& interact, plugin::ActionArgs& in) override {
    return key<propsets::InteractActionKeyDown_InArgs>("keyDown", interact, in);
  }
  OfxStatus keyUp(plugin::Interact& interact, plugin::ActionArgs& in) override {
    return key<propsets::InteractActionKeyUp_InArgs>("keyUp", interact, in);
  }
  OfxStatus keyRepeat(plugin::Interact& interact, plugin::ActionArgs& in) override {
    return key<propsets::InteractActionKeyRepeat_InArgs>("keyRepeat", interact, in);
  }
  OfxStatus gainFocus(plugin::Interact&, plugin::ActionArgs&) override {
    return record("gainFocus");
  }
  OfxStatus loseFocus(plugin::Interact&, plugin::ActionArgs&) override {
    return record("loseFocus");
  }
  OfxStatus otherAction(const char* action, const void* handle, OfxPropertySetHandle,
                        OfxPropertySetHandle) override {
    otherHandle = handle;
    return record(action);
  }

 private:
  OfxStatus record(const std::string& action) {
    ran.push_back(action);
    return kOfxStatOK;
  }

  template <class Args>
  OfxStatus pen(const char* action, plugin::Interact& interact, plugin::ActionArgs& in) {
    const auto args = in.as<Args>();
    penPosition = args.penPosition();
    penViewportPosition = args.penViewportPosition();
    penPressure = args.penPressure();
    effect = interact.effectHandle();
    effectViaWrapper = interact.effect().handle();
    instanceData = interact.instanceData();
    interact.redraw();
    return record(action);
  }

  template <class Args>
  OfxStatus key(const char* action, plugin::Interact& interact, plugin::ActionArgs& in) {
    const auto args = in.as<Args>();
    keySym = args.keySym();
    keyString = args.keyString();
    interact.swapBuffers();
    return record(action);
  }
};

// An overlay that implements no action at all.
class Silent : public plugin::InteractPlugin<Silent> {};

// A host's interact that counts the overlay's requests, and can be told to
// refuse a redraw.
class CountingInstance : public host::InteractInstance {
 public:
  using host::InteractInstance::InteractInstance;
  ~CountingInstance() override { destroy(); }

  void redrawRequested() override {
    if (refuseRedraw)
      throw openfx::OfxException(kOfxStatErrImageFormat, "no redraw now");
    ++redraws;
  }
  void buffersSwapped() override { ++swaps; }

  int redraws = 0;
  int swaps = 0;
  bool refuseRedraw = false;
};

// The suites an overlay needs: the effect's, and the interact suite.
openfx::SuiteContainer overlaySuites(const tests::Effect& effect) {
  openfx::SuiteContainer suites = effect.suites;
  suites.add(kOfxInteractSuite, 1, host::interactSuite());
  return suites;
}

// An effect instance and an overlay of type Overlay, which the host drives
// through the overlay's entry point.
template <class Overlay, class Instance = CountingInstance>
struct WithOverlay {
  WithOverlay()
      : instance(*effect.contextDescriptor),
        descriptor(effect.plugin, entryPoint(effect), true),
        interact(descriptor, instance) {}

  static OfxPluginEntryPoint* entryPoint(const tests::Effect& effect) {
    return reinterpret_cast<OfxPluginEntryPoint*>(
        Overlay::entryPoint(overlaySuites(effect)));
  }

  tests::Effect effect;
  tests::Instance instance;
  host::InteractDescriptor descriptor;
  Instance interact;
};

}  // namespace

TEST_CASE(each_interact_action_reaches_its_virtual) {
  Recorder::instance().ran.clear();
  WithOverlay<Recorder> overlay;
  Recorder& recorder = Recorder::instance();
  host::InteractInstance& interact = overlay.interact;

  CHECK(overlay.descriptor.describe() == kOfxStatOK);
  CHECK(interact.create() == kOfxStatOK);
  CHECK(interact.penDown({1, 2}, {10, 20}, 1.0) == kOfxStatOK);
  CHECK(interact.penMotion({3, 4}, {30, 40}, 0.75) == kOfxStatOK);
  CHECK(interact.penUp({5, 6}, {50, 60}, 0.0) == kOfxStatOK);
  CHECK(interact.keyDown(kOfxKey_a, "a") == kOfxStatOK);
  CHECK(interact.keyRepeat(kOfxKey_b, "b") == kOfxStatOK);
  CHECK(interact.keyUp(kOfxKey_Escape, "") == kOfxStatOK);
  CHECK(interact.gainFocus() == kOfxStatOK);
  CHECK(interact.loseFocus() == kOfxStatOK);
  interact.destroy();

  const std::vector<std::string> expected = {"describe",  "createInstance", "penDown",
                                             "penMotion", "penUp",          "keyDown",
                                             "keyRepeat", "keyUp",          "gainFocus",
                                             "loseFocus", "destroyInstance"};
  CHECK(recorder.ran == expected);
  // What the last pen and key actions carried.
  CHECK(recorder.penPosition.x == 5 && recorder.penPosition.y == 6);
  CHECK(recorder.penViewportPosition.x == 50 && recorder.penViewportPosition.y == 60);
  CHECK(recorder.penPressure == 0.0);
  CHECK(recorder.keySym == kOfxKey_Escape);
  CHECK(recorder.keyString.empty());
}

// A descriptor belongs to no effect instance, while an instance knows its
// effect, holds the overlay's own data and keeps the parameters it is slaved
// to, in the order the overlay gave them.
TEST_CASE(an_interact_knows_its_effect_its_data_and_its_parameters) {
  WithOverlay<Recorder> overlay;
  Recorder& recorder = Recorder::instance();
  CHECK(overlay.descriptor.describe() == kOfxStatOK);
  CHECK(recorder.describedEffect == nullptr);

  CHECK(overlay.interact.create() == kOfxStatOK);
  const std::vector<std::string> slaved = {"centre", "radius", "colour"};
  CHECK(overlay.interact.slaveToParams() == slaved);
  CHECK(overlay.interact.penDown({0, 0}, {0, 0}, 1.0) == kOfxStatOK);
  CHECK(recorder.effect == overlay.instance.handle());
  CHECK(recorder.effectViaWrapper == overlay.instance.handle());
  CHECK(recorder.instanceData == &recorder.state);
}

// An overlay can tell a host with no suggested colour from one that suggests black.
TEST_CASE(an_overlay_reads_the_colour_the_host_suggests_if_there_is_one) {
  WithOverlay<Recorder> overlay;
  const plugin::Interact interact(overlay.interact.handle(),
                                  overlaySuites(overlay.effect));
  const OfxPropertySuiteV1* suite = host::PropertySet::suite();
  double rgb[3] = {-1, -1, -1};
  CHECK(suite->propGetDouble(overlay.interact.props().handle(),
                             kOfxInteractPropSuggestedColour, 0,
                             rgb) == kOfxStatReplyDefault);
  CHECK(suite->propGetDoubleN(overlay.interact.props().handle(),
                              kOfxInteractPropSuggestedColour, 3,
                              rgb) == kOfxStatReplyDefault);
  CHECK(rgb[0] == -1);
  CHECK(!interact.suggestedColour());
  CHECK(thrownStatus([&] { interact.accessor().suggestedColour(); }) ==
        kOfxStatReplyDefault);
  CHECK(interact.accessor().soft().suggestedColour().r == 0);

  overlay.interact.setSuggestedColour(OfxRGBColourD{0, 0, 0});
  CHECK(interact.suggestedColour().has_value());
  overlay.interact.setSuggestedColour(OfxRGBColourD{0.25, 0.5, 0.75});
  CHECK(interact.suggestedColour()->b == 0.75);
  overlay.interact.setSuggestedColour(std::nullopt);
  CHECK(!interact.suggestedColour());
}

TEST_CASE(an_overlays_requests_reach_its_host) {
  WithOverlay<Recorder> overlay;
  CHECK(overlay.interact.create() == kOfxStatOK);
  CHECK(overlay.interact.penDown({0, 0}, {0, 0}, 1.0) == kOfxStatOK);
  CHECK(overlay.interact.penUp({0, 0}, {0, 0}, 0.0) == kOfxStatOK);
  CHECK(overlay.interact.keyDown(kOfxKey_space, " ") == kOfxStatOK);
  CHECK(overlay.interact.redraws == 2);
  CHECK(overlay.interact.swaps == 1);

  // The host refuses the redraw: Interact::redraw() throws the host's status,
  // and the overlay's dispatch returns that status to the host.
  overlay.interact.refuseRedraw = true;
  CHECK(overlay.interact.penMotion({0, 0}, {0, 0}, 1.0) == kOfxStatErrImageFormat);
  CHECK(overlay.interact.redraws == 2);
}

// The base InteractInstance accepts both requests and does nothing with them.
TEST_CASE(a_host_that_ignores_an_overlays_requests_still_accepts_them) {
  WithOverlay<Recorder, host::InteractInstance> overlay;
  CHECK(overlay.interact.create() == kOfxStatOK);
  CHECK(overlay.interact.penDown({0, 0}, {0, 0}, 1.0) == kOfxStatOK);
  CHECK(overlay.interact.keyDown(kOfxKey_space, " ") == kOfxStatOK);
}

// Only an instance can be redrawn or have its buffers swapped.
TEST_CASE(the_interact_suite_refuses_a_request_on_a_descriptor) {
  WithOverlay<Recorder> overlay;
  plugin::Interact onDescriptor(overlay.descriptor.handle(),
                                overlaySuites(overlay.effect));
  CHECK(thrownStatus([&] { onDescriptor.redraw(); }) == kOfxStatErrBadHandle);
  CHECK(thrownStatus([&] { onDescriptor.swapBuffers(); }) == kOfxStatErrBadHandle);
  CHECK(onDescriptor.effectHandle() == nullptr);
  CHECK(onDescriptor.instanceData() == nullptr);

  const OfxInteractSuiteV1* suite = host::interactSuite();
  CHECK(suite->interactRedraw(nullptr) == kOfxStatErrBadHandle);
  CHECK(suite->interactSwapBuffers(nullptr) == kOfxStatErrBadHandle);
  CHECK(suite->interactGetPropertySet(overlay.interact.handle(), nullptr) ==
        kOfxStatErrBadHandle);
  OfxPropertySetHandle props = nullptr;
  CHECK(suite->interactGetPropertySet(nullptr, &props) == kOfxStatErrBadHandle);
  CHECK(overlay.interact.redraws == 0);
  CHECK(overlay.interact.swaps == 0);
}

TEST_CASE(an_overlay_that_implements_nothing_declines_every_action) {
  WithOverlay<Silent> overlay;
  host::InteractInstance& interact = overlay.interact;
  CHECK(overlay.descriptor.describe() == kOfxStatReplyDefault);
  CHECK(interact.create() == kOfxStatReplyDefault);
  CHECK(interact.penDown({0, 0}, {0, 0}, 1.0) == kOfxStatReplyDefault);
  CHECK(interact.penMotion({0, 0}, {0, 0}, 1.0) == kOfxStatReplyDefault);
  CHECK(interact.penUp({0, 0}, {0, 0}, 0.0) == kOfxStatReplyDefault);
  CHECK(interact.keyDown(kOfxKey_a, "a") == kOfxStatReplyDefault);
  CHECK(interact.keyRepeat(kOfxKey_a, "a") == kOfxStatReplyDefault);
  CHECK(interact.keyUp(kOfxKey_a, "a") == kOfxStatReplyDefault);
  CHECK(interact.gainFocus() == kOfxStatReplyDefault);
  CHECK(interact.loseFocus() == kOfxStatReplyDefault);
  CHECK(overlay.descriptor.call(kOfxInteractActionDraw, interact, nullptr) ==
        kOfxStatReplyDefault);
  CHECK(overlay.descriptor.call("com.example.HostAction", interact, nullptr) ==
        kOfxStatReplyDefault);
}

// An action an overlay does not know goes to otherAction() with its handle
// untouched, whatever the handle is, and needs no suites. A known action
// without suites, or with no handle, reaches no virtual.
TEST_CASE(an_overlays_dispatch_without_suites_or_handle_reaches_no_virtual) {
  Recorder overlay;  // not the entry point's instance, and given no suites
  int notAnInteract = 0;
  CHECK(overlay.dispatch("com.example.HostAction", &notAnInteract, nullptr, nullptr) ==
        kOfxStatOK);
  CHECK(overlay.otherHandle == &notAnInteract);

  WithOverlay<Recorder> withOverlay;
  CHECK(overlay.dispatch(kOfxInteractActionPenDown, withOverlay.interact.handle(),
                         nullptr, nullptr) == kOfxStatErrMissingHostFeature);
  overlay.setSuites(overlaySuites(withOverlay.effect));
  CHECK(overlay.dispatch(kOfxInteractActionGainFocus, nullptr, nullptr, nullptr) ==
        kOfxStatReplyDefault);
  const std::vector<std::string> expected = {"com.example.HostAction"};
  CHECK(overlay.ran == expected);
}

// The entry point that entryPoint() returns dispatches to instance(), which
// has the suites that entryPoint() was given.
TEST_CASE(entry_point_gives_the_overlay_its_suites) {
  const tests::Effect effect;
  const openfx::SuiteContainer suites = overlaySuites(effect);
  void* entry = Silent::entryPoint(suites);
  CHECK(entry == reinterpret_cast<void*>(&Silent::mainEntry));
  CHECK(Silent::instance().suites().get<OfxInteractSuiteV1>() == host::interactSuite());
  CHECK(Silent::instance().suites().get<OfxImageEffectSuiteV1>() ==
        effect.suites.get<OfxImageEffectSuiteV1>());
}

TEST_CASE(an_interact_needs_the_interact_suite) {
  CHECK_THROWS_AS(plugin::Interact(nullptr, nullptr, nullptr),
                  openfx::SuiteNotFoundException);
  const tests::Effect effect;  // a host with no interact suite
  CHECK(thrownStatus([&] { plugin::Interact interact(nullptr, effect.suites); }) ==
        kOfxStatErrMissingHostFeature);
}

TEST_CASE(an_interact_descriptor_needs_an_entry_point) {
  tests::Effect effect;
  CHECK_THROWS_AS(host::InteractDescriptor(effect.plugin, nullptr, true),
                  std::runtime_error);
}

namespace {

// A host's interact whose hook throws before DestroyInstance is sent.
class ThrowsOnDestroy : public host::InteractInstance {
 public:
  using host::InteractInstance::InteractInstance;

 protected:
  void beforeAction(const char* action, host::PropertySet*) override {
    if (std::string_view(action) == kOfxActionDestroyInstance)
      throw std::runtime_error("hook");
  }
};

}  // namespace

// destroy() runs in destructors, so it logs an exception and goes no further.
TEST_CASE(destroying_an_interact_logs_an_exception_from_a_hook) {
  Recorder::instance().ran.clear();
  WithOverlay<Recorder, ThrowsOnDestroy> overlay;
  CHECK(overlay.interact.create() == kOfxStatOK);
  const tests::LogCapture log(openfx::Logger::Level::Error);
  overlay.interact.destroy();
  CHECK(log.messages.find("destroy interact instance") != std::string::npos);
  const std::vector<std::string> expected = {"createInstance"};
  CHECK(Recorder::instance().ran == expected);
  overlay.interact.destroy();  // once only, even after a failure
}

namespace {

// An interact's state, which counts the states alive and the pen presses.
struct PenCount {
  explicit PenCount(plugin::Interact& interact) : effect(interact.effectHandle()) {
    ++alive;
  }
  ~PenCount() { --alive; }
  PenCount(const PenCount&) = delete;
  PenCount& operator=(const PenCount&) = delete;

  OfxImageEffectHandle effect;
  int presses = 0;
  static inline int alive = 0;
};

class Counter : public plugin::InteractPlugin<Counter, PenCount> {
 public:
  OfxStatus createStatus = kOfxStatOK;
  OfxStatus describeState = kOfxStatOK;

 protected:
  OfxStatus describe(plugin::Interact& interact) override {
    describeState = thrownStatus([&] { (void)state(interact); });
    return kOfxStatOK;
  }
  OfxStatus createInstance(plugin::Interact&) override { return createStatus; }
  OfxStatus penDown(plugin::Interact& interact, plugin::ActionArgs&) override {
    ++state(interact).presses;
    return kOfxStatOK;
  }
};

}  // namespace

TEST_CASE(each_interact_instance_keeps_its_own_state) {
  Counter::instance().createStatus = kOfxStatOK;
  WithOverlay<Counter> overlay;
  CHECK(overlay.descriptor.describe() == kOfxStatOK);
  CHECK(Counter::instance().describeState == kOfxStatErrBadHandle);

  CountingInstance second(overlay.descriptor, overlay.instance);
  CHECK(overlay.interact.create() == kOfxStatOK);
  CHECK(second.create() == kOfxStatOK);
  CHECK(PenCount::alive == 2);
  CHECK(overlay.interact.penDown({0, 0}, {0, 0}, 1.0) == kOfxStatOK);
  CHECK(overlay.interact.penDown({0, 0}, {0, 0}, 1.0) == kOfxStatOK);
  CHECK(second.penDown({0, 0}, {0, 0}, 1.0) == kOfxStatOK);
  const openfx::SuiteContainer suites = overlaySuites(overlay.effect);
  const plugin::Interact first(overlay.interact.handle(), suites);
  CHECK(Counter::state(first).presses == 2);
  CHECK(Counter::state(first).effect == overlay.instance.handle());
  CHECK(Counter::state(plugin::Interact(second.handle(), suites)).presses == 1);

  overlay.interact.destroy();
  CHECK(PenCount::alive == 1);
  CHECK(first.instanceData() == nullptr);
  second.destroy();
  CHECK(PenCount::alive == 0);

  // An instance that fails to be created keeps no state.
  Counter::instance().createStatus = kOfxStatErrMemory;
  CountingInstance failed(overlay.descriptor, overlay.instance);
  CHECK(failed.create() == kOfxStatErrMemory);
  CHECK(PenCount::alive == 0);
  Counter::instance().createStatus = kOfxStatOK;
}

// Effect code can redraw every live overlay of one effect instance, and no
// other.
TEST_CASE(an_effect_can_redraw_all_its_overlays) {
  WithOverlay<Counter> overlay;
  CountingInstance second(overlay.descriptor, overlay.instance);
  tests::Instance otherEffect(*overlay.effect.contextDescriptor);
  CountingInstance other(overlay.descriptor, otherEffect);
  CHECK(overlay.interact.create() == kOfxStatOK);
  CHECK(second.create() == kOfxStatOK);
  CHECK(other.create() == kOfxStatOK);

  Counter& counter = Counter::instance();
  CHECK(counter.interactsOf(overlay.instance.handle()).size() == 2);
  counter.redrawOverlays(overlay.instance.handle());
  CHECK(overlay.interact.redraws == 1 && second.redraws == 1 && other.redraws == 0);

  second.destroy();
  counter.redrawOverlays(overlay.instance.handle());
  CHECK(overlay.interact.redraws == 2 && second.redraws == 1 && other.redraws == 0);
  counter.redrawOverlays(otherEffect.handle());
  CHECK(other.redraws == 1);

  overlay.interact.destroy();
  other.destroy();
  CHECK(counter.interactsOf(overlay.instance.handle()).empty());
  CHECK(counter.interactsOf(otherEffect.handle()).empty());
}
