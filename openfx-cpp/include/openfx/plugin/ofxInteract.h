// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

// Plugin-side interacts: a wrapper over OfxInteractHandle and the action
// dispatcher for an overlay, mirroring ImageEffect and ImageEffectPlugin.
//
//   class Crosshair : public InteractPlugin<Crosshair> {
//    protected:
//     OfxStatus draw(Interact& interact, ActionArgs& in) override { ... }
//     OfxStatus penDown(Interact& interact, ActionArgs& in) override { ... }
//   };
//
//   // in the effect's describe():
//   effect.descriptor().setOverlayInteractV2(Crosshair::entryPoint(suites));
//
// Wiring: an overlay's actions arrive at a bare C entry point, and none of its
// arguments (the action, the interact handle and the in and out arguments) can
// carry the suites. The suites belong to the ImageEffectPlugin that owns the
// overlay. That plugin has to mention the overlay in one place anyway, when it
// registers the entry point on its effect descriptor, so it hands over the
// suites there. entryPoint() copies the owner's suites onto instance(), the
// single overlay object that the trampoline dispatches to, and returns the
// trampoline.
//
// Every overlay object keeps its own copy of the suites, set by setSuites(). A
// plugin that registers mainEntry itself calls instance().setSuites(suites). A
// plugin that creates its own overlay objects and calls their dispatch() gives
// each object its suites first. An overlay with no suites logs the reason and
// returns kOfxStatErrMissingHostFeature from every action that has a virtual.

#include <ofxCore.h>
#include <ofxDrawSuite.h>
#include <ofxImageEffect.h>
#include <ofxInteract.h>
#include <ofxKeySyms.h>

#include <algorithm>
#include <initializer_list>
#include <mutex>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "openfx/ofxExceptions.h"
#include "openfx/ofxLog.h"
#include "openfx/ofxPropsAccess.h"
#include "openfx/ofxStatusStrings.h"
#include "openfx/ofxSuites.h"
#include "openfx/ofxVisibility.h"
#include "openfx/plugin/ofxDraw.h"
#include "openfx/plugin/ofxEffect.h"
#include "openfx/plugin/ofxPropSetAccessors.h"

OPENFX_HIDDEN_BEGIN

namespace openfx::plugin {

namespace detail {

inline const OfxInteractSuiteV1* requireInteractSuite(const OfxInteractSuiteV1* suite) {
  if (!suite)
    throw SuiteNotFoundException(kOfxStatErrMissingHostFeature, kOfxInteractSuite);
  return suite;
}

}  // namespace detail

// An interact descriptor or instance. It gives access to the interact's property
// set, the effect that the interact belongs to, and the two requests a plugin
// may make of its host through the interact suite. The current action decides
// whether accessor() or descriptor() applies, exactly as for ImageEffect. An
// Interact copies the suite pointers it needs, so a temporary SuiteContainer may
// be destroyed once the Interact is constructed.
class Interact {
 public:
  Interact(OfxInteractHandle interact, const SuiteContainer& suites)
      : Interact(interact, suites.get<OfxInteractSuiteV1>(),
                 suites.get<OfxPropertySuiteV1>(), suites.get<OfxImageEffectSuiteV1>(),
                 suites.get<OfxParameterSuiteV1>()) {}

  // The image effect and parameter suites are needed only by effect().
  Interact(OfxInteractHandle interact, const OfxInteractSuiteV1* interactSuite,
           const OfxPropertySuiteV1* propSuite,
           const OfxImageEffectSuiteV1* effectSuite = nullptr,
           const OfxParameterSuiteV1* paramSuite = nullptr)
      : suite_(detail::requireInteractSuite(interactSuite)), propSuite_(propSuite),
        effectSuite_(effectSuite), paramSuite_(paramSuite), interact_(interact),
        props_(interact, suite_, propSuite) {}

  OfxInteractHandle handle() const { return interact_; }
  PropertyAccessor& props() { return props_; }

  propsets::InteractInstance accessor() const {
    return propsets::InteractInstance(props_);
  }
  propsets::InteractDescriptor descriptor() const {
    return propsets::InteractDescriptor(props_);
  }

  // Ask the host to swap the interact's double buffer. Only a custom
  // parameter interact needs this; an image effect overlay does not.
  void swapBuffers() {
    check(suite_->interactSwapBuffers(interact_), "interactSwapBuffers");
  }

  // Ask the host to send the Draw action again, because something the overlay
  // shows has changed.
  void redraw() { check(suite_->interactRedraw(interact_), "interactRedraw"); }

  // The effect instance this interact was created for (kOfxPropEffectInstance),
  // or null on a descriptor, which does not belong to an instance yet.
  OfxImageEffectHandle effectHandle() const {
    return static_cast<OfxImageEffectHandle>(
        props_.soft().get<PropId::OfxPropEffectInstance>());
  }

  // The effect as an ImageEffect, for access to its parameters and clips.
  ImageEffect effect() const {
    return ImageEffect(effectHandle(), effectSuite_, propSuite_, paramSuite_);
  }

  // Ask the host to redraw this interact whenever a parameter of the effect
  // changes (kOfxInteractPropSlaveToParam). Call this while creating the
  // instance, once for each parameter that the overlay shows. Each call appends
  // its parameter after the ones already set, since the specification has a
  // plugin set index 0, then index 1, and so on. If the host has not created the
  // property yet, the list starts out empty.
  void slaveToParam(std::string_view name) {
    const std::string param(name);
    props_.set<PropId::OfxInteractPropSlaveToParam>(
        param.c_str(), props_.soft().getDimension<PropId::OfxInteractPropSlaveToParam>());
  }

  // The same for several parameters at once: slaveToParams({"centre", "radius"}).
  void slaveToParams(std::initializer_list<std::string_view> names) {
    for (std::string_view name : names) slaveToParam(name);
  }

  // Per-instance state that the overlay keeps between actions. The overlay
  // allocates the state in createInstance and frees it in destroyInstance.
  // Null on a descriptor.
  void* instanceData() const { return props_.soft().get<PropId::OfxPropInstanceData>(); }
  void setInstanceData(void* data) { props_.set<PropId::OfxPropInstanceData>(data); }

 private:
  static void check(OfxStatus status, const char* what) {
    if (status != kOfxStatOK)
      throw OfxException(status, what);
  }

  const OfxInteractSuiteV1* suite_;
  const OfxPropertySuiteV1* propSuite_;
  const OfxImageEffectSuiteV1* effectSuite_;
  const OfxParameterSuiteV1* paramSuite_;
  OfxInteractHandle interact_;
  PropertyAccessor props_;
};

// The arguments of the three pen actions, which have the same properties, and
// of the three key actions, so that one function can read any of them:
//   OfxStatus penDown(Interact& i, ActionArgs& in) override {
//     return grab(i, in.as<PenArgs>());
//   }
using PenArgs = propsets::InteractActionPenDown_InArgs;
using KeyArgs = propsets::InteractActionKeyDown_InArgs;
static_assert(std::is_same_v<PenArgs, propsets::InteractActionPenMotion_InArgs> &&
                  std::is_same_v<PenArgs, propsets::InteractActionPenUp_InArgs>,
              "the pen actions' arguments have the same properties");
static_assert(std::is_same_v<KeyArgs, propsets::InteractActionKeyUp_InArgs> &&
                  std::is_same_v<KeyArgs, propsets::InteractActionKeyRepeat_InArgs>,
              "the key actions' arguments have the same properties");

// The action dispatcher for one overlay, as ImageEffectPlugin is for an effect.
// Each action has a virtual function that takes the Interact and the action's
// arguments, and each defaults to "nothing to say about this". An action that
// has no virtual of its own goes to otherAction() with its raw arguments.
//
// Derived is the overlay class itself (CRTP). The host is given only a plain
// function pointer, so the overlay instance that the entry point dispatches to
// must be reachable without an object pointer.
//
// State, if given, is what each interact instance keeps between actions. The
// dispatcher makes one before createInstance(), from the Interact if State
// has such a constructor, else by default, keeps it in the instance's
// kOfxPropInstanceData, and deletes it after destroyInstance(), or after a
// createInstance() that fails. state(interact) returns it. With State, the
// overlay leaves kOfxPropInstanceData alone.
//
// The dispatcher also keeps track of the live interact instances of each
// effect instance, so that effect code can have them redrawn, for example when
// something that the overlay shows changes outside any parameter:
//   MyOverlay::instance().redrawOverlays(effect.handle());
template <class Derived, class State = void>
class InteractPlugin {
 public:
  virtual ~InteractPlugin() = default;
  InteractPlugin(const InteractPlugin&) = delete;
  InteractPlugin& operator=(const InteractPlugin&) = delete;

  // The one overlay object the trampoline dispatches to.
  static Derived& instance() {
    static Derived overlay;
    return overlay;
  }

  // Give this overlay object a copy of the suites that its actions need: the
  // interact and property suites for every action, the image effect and
  // parameter suites for Interact::effect(), and the draw suite for a Draw.
  void setSuites(const SuiteContainer& suites) { suites_ = suites; }

  // The suites that were passed to setSuites() or entryPoint().
  const SuiteContainer& suites() const { return suites_; }

  // Give instance() the suites that the overlay will need, and return the value
  // to put on the effect descriptor:
  //   effect.descriptor().setOverlayInteractV2(MyOverlay::entryPoint(suites));
  static void* entryPoint(const SuiteContainer& suites) {
    instance().setSuites(suites);
    return reinterpret_cast<void*>(&mainEntry);
  }

  // The overlay's main entry point, in the form OFX requires. The overlay
  // object is constructed on first use, possibly here. If its constructor
  // throws, the host receives the status that dispatch() would map the
  // exception to: kOfxStatFailed for anything but an OfxException or an
  // allocation failure.
  static OfxStatus mainEntry(const char* action, const void* handle,
                             OfxPropertySetHandle inArgs,
                             OfxPropertySetHandle outArgs) noexcept {
    return callAtCBoundary(
        [&] { return instance().dispatch(action, handle, inArgs, outArgs); });
  }

  // The state of an interact instance (see State above). Throws OfxException
  // with kOfxStatErrBadHandle if the interact has none, as a descriptor has
  // none.
  template <class S = State>
  static S& state(const Interact& interact) {
    static_assert(!std::is_void_v<S>, "give InteractPlugin a State to keep");
    S* const state = static_cast<S*>(interact.instanceData());
    if (!state)
      throw OfxException(kOfxStatErrBadHandle, "the interact has no state");
    return *state;
  }

  // The live interact instances that this overlay object dispatches for, on
  // the effect instance `effect`.
  std::vector<OfxInteractHandle> interactsOf(OfxImageEffectHandle effect) const {
    std::vector<OfxInteractHandle> found;
    const std::lock_guard<std::mutex> lock(liveMutex_);
    for (const auto& [owner, interact] : live_)
      if (owner == effect)
        found.push_back(interact);
    return found;
  }

  // Ask the host to redraw every live interact instance of this overlay on the
  // effect instance `effect`. Any thread may call this. Throws OfxException if
  // a redraw fails.
  void redrawOverlays(OfxImageEffectHandle effect) const {
    for (OfxInteractHandle interact : interactsOf(effect))
      Interact(interact, suites_).redraw();
  }

  // Map an action to its virtual, as ImageEffectPlugin::dispatch() does.
  OfxStatus dispatch(const char* action, const void* handle, OfxPropertySetHandle inArgs,
                     OfxPropertySetHandle outArgs) noexcept {
    return ::openfx::detail::runAction("interact ", action, [&] {
      return dispatchAction(action, handle, inArgs, outArgs);
    });
  }

 protected:
  virtual OfxStatus describe(Interact&) { return kOfxStatReplyDefault; }
  virtual OfxStatus createInstance(Interact&) { return kOfxStatReplyDefault; }
  virtual OfxStatus destroyInstance(Interact&) { return kOfxStatReplyDefault; }
  virtual OfxStatus draw(Interact&, ActionArgs&) { return kOfxStatReplyDefault; }
  virtual OfxStatus penDown(Interact&, ActionArgs&) { return kOfxStatReplyDefault; }
  virtual OfxStatus penMotion(Interact&, ActionArgs&) { return kOfxStatReplyDefault; }
  virtual OfxStatus penUp(Interact&, ActionArgs&) { return kOfxStatReplyDefault; }
  virtual OfxStatus keyDown(Interact&, ActionArgs&) { return kOfxStatReplyDefault; }
  virtual OfxStatus keyUp(Interact&, ActionArgs&) { return kOfxStatReplyDefault; }
  virtual OfxStatus keyRepeat(Interact&, ActionArgs&) { return kOfxStatReplyDefault; }
  virtual OfxStatus gainFocus(Interact&, ActionArgs&) { return kOfxStatReplyDefault; }
  virtual OfxStatus loseFocus(Interact&, ActionArgs&) { return kOfxStatReplyDefault; }

  // Receives every action that has no virtual above, such as an action specific
  // to the host, with its arguments exactly as the host passed them.
  virtual OfxStatus otherAction(const char* /*action*/, const void* /*handle*/,
                                OfxPropertySetHandle /*inArgs*/,
                                OfxPropertySetHandle /*outArgs*/) {
    return kOfxStatReplyDefault;
  }

 private:
  // Only the overlay class itself constructs an InteractPlugin, through instance().
  InteractPlugin() = default;
  friend Derived;

  // One entry per interact action, each with a thunk that calls the action's
  // virtual with the arguments that virtual takes. As for an effect, the action
  // name is matched before anything is done with the handle, because only these
  // actions promise that the handle is an interact. Every interact action's
  // outArgs is null.
  using ActionThunk = OfxStatus (*)(InteractPlugin&, Interact&, ActionArgs&);

  static ActionThunk findInteractAction(std::string_view name) {
    struct Entry {
      std::string_view name;
      ActionThunk thunk;
    };
    static constexpr Entry kActions[] = {
        {kOfxActionDescribe, [](InteractPlugin& self, Interact& interact,
                                ActionArgs&) { return self.describe(interact); }},
        {kOfxActionCreateInstance, [](InteractPlugin& self, Interact& interact,
                                      ActionArgs&) { return self.create(interact); }},
        {kOfxActionDestroyInstance, [](InteractPlugin& self, Interact& interact,
                                       ActionArgs&) { return self.destroy(interact); }},
        {kOfxInteractActionDraw, [](InteractPlugin& self, Interact& interact,
                                    ActionArgs& in) { return self.draw(interact, in); }},
        {kOfxInteractActionPenDown,
         [](InteractPlugin& self, Interact& interact, ActionArgs& in) {
           return self.penDown(interact, in);
         }},
        {kOfxInteractActionPenMotion,
         [](InteractPlugin& self, Interact& interact, ActionArgs& in) {
           return self.penMotion(interact, in);
         }},
        {kOfxInteractActionPenUp,
         [](InteractPlugin& self, Interact& interact, ActionArgs& in) {
           return self.penUp(interact, in);
         }},
        {kOfxInteractActionKeyDown,
         [](InteractPlugin& self, Interact& interact, ActionArgs& in) {
           return self.keyDown(interact, in);
         }},
        {kOfxInteractActionKeyUp,
         [](InteractPlugin& self, Interact& interact, ActionArgs& in) {
           return self.keyUp(interact, in);
         }},
        {kOfxInteractActionKeyRepeat,
         [](InteractPlugin& self, Interact& interact, ActionArgs& in) {
           return self.keyRepeat(interact, in);
         }},
        {kOfxInteractActionGainFocus,
         [](InteractPlugin& self, Interact& interact, ActionArgs& in) {
           return self.gainFocus(interact, in);
         }},
        {kOfxInteractActionLoseFocus,
         [](InteractPlugin& self, Interact& interact, ActionArgs& in) {
           return self.loseFocus(interact, in);
         }},
    };
    for (const Entry& entry : kActions)
      if (entry.name == name)
        return entry.thunk;
    return nullptr;
  }

  OfxStatus dispatchAction(const char* action, const void* handle,
                           OfxPropertySetHandle inArgs, OfxPropertySetHandle outArgs) {
    const ActionThunk thunk = findInteractAction(action);
    if (!thunk)
      return otherAction(action, handle, inArgs, outArgs);
    // dispatch() logs this exception and turns it into a status.
    if (suites_.suites.empty())
      throw SuiteNotFoundException(kOfxStatErrMissingHostFeature,
                                   "the overlay has no suites: give it them with "
                                   "setSuites() or entryPoint()");
    if (!handle)
      return kOfxStatReplyDefault;

    Interact interact(static_cast<OfxInteractHandle>(const_cast<void*>(handle)), suites_);
    ActionArgs in(inArgs, suites_);
    return thunk(*this, interact, in);
  }

  // createInstance(), with the instance's state made before it and the
  // instance recorded as live after it succeeds.
  OfxStatus create(Interact& interact) {
    if constexpr (!std::is_void_v<State>) {
      if constexpr (std::is_constructible_v<State, Interact&>)
        interact.setInstanceData(new State(interact));
      else
        interact.setInstanceData(new State());
    }
    OfxStatus status = kOfxStatFailed;
    try {
      status = createInstance(interact);
    } catch (...) {
      deleteState(interact);
      throw;
    }
    if (status != kOfxStatOK && status != kOfxStatReplyDefault) {
      deleteState(interact);
      return status;
    }
    const std::lock_guard<std::mutex> lock(liveMutex_);
    live_.emplace_back(interact.effectHandle(), interact.handle());
    return status;
  }

  // destroyInstance(), with the instance forgotten and its state deleted
  // whatever destroyInstance() does.
  OfxStatus destroy(Interact& interact) {
    {
      const std::lock_guard<std::mutex> lock(liveMutex_);
      live_.erase(std::remove_if(live_.begin(), live_.end(),
                                 [&](const auto& entry) {
                                   return entry.second == interact.handle();
                                 }),
                  live_.end());
    }
    OfxStatus status = kOfxStatFailed;
    try {
      status = destroyInstance(interact);
    } catch (...) {
      deleteState(interact);
      throw;
    }
    deleteState(interact);
    return status;
  }

  static void deleteState(Interact& interact) {
    if constexpr (!std::is_void_v<State>) {
      delete static_cast<State*>(interact.instanceData());
      interact.setInstanceData(nullptr);
    }
  }

  SuiteContainer suites_;
  mutable std::mutex liveMutex_;
  std::vector<std::pair<OfxImageEffectHandle, OfxInteractHandle>> live_;
};

}  // namespace openfx::plugin

OPENFX_HIDDEN_END
