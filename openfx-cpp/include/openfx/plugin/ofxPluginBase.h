// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

// A base class that turns the image effect actions into virtual functions with
// typed arguments, plus the boilerplate that a plugin binary needs. An action
// that has no virtual of its own, such as an OpenGL context action or an action
// specific to the host, goes to otherAction() with its arguments as the host
// passed them.
//
//   class MyPlugin : public openfx::plugin::ImageEffectPlugin {
//    public:
//     static constexpr const char* kIdentifier = "com.example.MyPlugin";
//    protected:
//     OfxStatus describe(ImageEffect& effect) override { ... }
//     OfxStatus render(ImageEffect& effect, ActionArgs& in) override { ... }
//   };
//
// The binary exports the two functions that every OFX binary exports. For one
// plugin, PluginEntry implements them:
//
//   using Entry = openfx::plugin::PluginEntry<MyPlugin>;
//   int OfxGetNumberOfPlugins(void) { return Entry::numberOfPlugins(); }
//   OfxPlugin* OfxGetPlugin(int nth) { return Entry::get(nth); }
//
// For several plugins, PluginEntries implements them, and the host finds the
// plugins in the order listed:
//
//   using Entries = openfx::plugin::PluginEntries<Blur, Sharpen, Gain>;
//   int OfxGetNumberOfPlugins(void) { return Entries::numberOfPlugins(); }
//   OfxPlugin* OfxGetPlugin(int nth) { return Entries::get(nth); }

#include <ofxColour.h>
#include <ofxCore.h>
#include <ofxDialog.h>
#include <ofxDrawSuite.h>
#include <ofxGPURender.h>
#include <ofxImageEffect.h>
#include <ofxInteract.h>
#include <ofxMemory.h>
#include <ofxMessage.h>
#include <ofxMultiThread.h>
#include <ofxParam.h>
#include <ofxParametricParam.h>
#include <ofxProgress.h>
#include <ofxProperty.h>
#include <ofxTimeLine.h>

#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>

#include "openfx/ofxEnums.h"
#include "openfx/ofxExceptions.h"
#include "openfx/ofxLog.h"
#include "openfx/ofxStatusStrings.h"
#include "openfx/ofxSuites.h"
#include "openfx/plugin/ofxEffect.h"

namespace openfx::plugin {

class ImageEffectPlugin {
 public:
  // The version reported in the OfxPlugin struct. A derived class redefines
  // these constants along with the mandatory kIdentifier.
  static constexpr unsigned kVersionMajor = 1;
  static constexpr unsigned kVersionMinor = 0;

  ImageEffectPlugin() = default;
  virtual ~ImageEffectPlugin() = default;
  ImageEffectPlugin(const ImageEffectPlugin&) = delete;
  ImageEffectPlugin& operator=(const ImageEffectPlugin&) = delete;

  // The suites fetched in the Load action, for the wrappers that take them.
  const SuiteContainer& suites() const { return suites_; }

  const OfxHost* host() const { return host_; }

  // The host's own properties, such as whether it supports tiles. Throws
  // OfxException with kOfxStatErrBadHandle before setHost, and
  // SuiteNotFoundException before Load has fetched the suites.
  propsets::ImageEffectHost hostProps() const {
    if (!host_)
      throw OfxException(kOfxStatErrBadHandle, "no host");
    return propsets::ImageEffectHost(host_->host, suites_);
  }

  // Called from the plugin's setHost trampoline, before any action.
  void setHost(OfxHost* host) { host_ = host; }

  // Map an action to its virtual. The action implementations may throw, and an
  // exception becomes a status: an OfxException's code, kOfxStatErrMemory for
  // std::bad_alloc, or kOfxStatFailed for anything else. At debug level, each
  // action and its status are logged.
  OfxStatus dispatch(const char* action, const void* handle, OfxPropertySetHandle inArgs,
                     OfxPropertySetHandle outArgs) noexcept {
    return ::openfx::detail::runAction(
        "", action, [&] { return dispatchAction(action, handle, inArgs, outArgs); });
  }

  // Fetch into `suites` every suite in OPENFX_STANDARD_SUITES (ofxSuiteList.h)
  // that `host` has. The property, image effect and parameter suites (V1) are
  // required, and any other suite is simply absent if the host lacks it.
  // Returns kOfxStatErrMissingHostFeature if there is no host, or if the host
  // lacks a required suite, which is also logged. Even then, the suites that
  // the host does have are fetched.
  //
  // dispatch() calls this in the Load action. A plugin with its own main entry
  // calls fetchSuites() from that entry instead, before passing any action on
  // to dispatch().
  static OfxStatus fetchSuites(const OfxHost* host, SuiteContainer& suites) {
    if (!host)
      return kOfxStatErrMissingHostFeature;
#define OPENFX_FETCH_FROM_HOST(suiteType, suiteName, suiteVersion) \
  OPENFX_FETCH_SUITE(suites, host, suiteName, suiteVersion, suiteType);
    OPENFX_STANDARD_SUITES(OPENFX_FETCH_FROM_HOST)
#undef OPENFX_FETCH_FROM_HOST
    if (!suites.has<OfxPropertySuiteV1>() || !suites.has<OfxImageEffectSuiteV1>() ||
        !suites.has<OfxParameterSuiteV1>()) {
      Logger::error(
          "host is missing one of the property, image effect and parameter suites");
      return kOfxStatErrMissingHostFeature;
    }
    return kOfxStatOK;
  }

  // The same, into this plugin's own suites().
  OfxStatus fetchSuites(const OfxHost* host) { return fetchSuites(host, suites_); }

 protected:
  // Every action defaults to "I have nothing to say about this", which is the
  // status a plugin must return for an action that it does not implement.
  virtual OfxStatus load() { return kOfxStatReplyDefault; }
  virtual OfxStatus unload() { return kOfxStatReplyDefault; }
  virtual OfxStatus describe(ImageEffect&) { return kOfxStatReplyDefault; }
  // The context stays valid until describeInContext returns.
  virtual OfxStatus describeInContext(ImageEffect&, std::string_view) {
    return kOfxStatReplyDefault;
  }
  virtual OfxStatus createInstance(ImageEffect&) { return kOfxStatReplyDefault; }
  virtual OfxStatus destroyInstance(ImageEffect&) { return kOfxStatReplyDefault; }
  // By default, InstanceChanged goes to changedParam() or changedClip(), with
  // the action's arguments read and the name copied, so a hook may make any
  // suite call and still use the name. A plugin that needs the raw arguments,
  // such as the render scale, overrides instanceChanged() itself. A change
  // reason that the specification doesn't list, or none, reaches the hook as
  // ChangeReason::UserEdited, and is logged.
  virtual OfxStatus instanceChanged(ImageEffect& effect, ActionArgs& in) {
    // Read softly, so that a host that leaves an argument out doesn't fail the
    // action for a plugin that has no hooks.
    const auto args = in.as<propsets::ActionInstanceChanged_InArgs>().soft();
    const std::string type(args.type());
    if (type != kOfxTypeParameter && type != kOfxTypeClip)
      return kOfxStatReplyDefault;
    const std::string name(args.name());
    std::optional<ChangeReason> reason = args.changeReasonEnum();
    if (!reason) {
      Logger::warn("InstanceChanged for {} has an unknown change reason", name);
      reason = ChangeReason::UserEdited;
    }
    const double time = args.time();
    return type == kOfxTypeParameter ? changedParam(effect, name, *reason, time)
                                     : changedClip(effect, name, *reason, time);
  }
  // Parameter `name` changed, for `reason`, at `time`.
  virtual OfxStatus changedParam(ImageEffect&, std::string_view /*name*/,
                                 ChangeReason /*reason*/, double /*time*/) {
    return kOfxStatReplyDefault;
  }
  // Clip `name` changed, for `reason`, at `time`, as when the host connects
  // or disconnects it.
  virtual OfxStatus changedClip(ImageEffect&, std::string_view /*name*/,
                                ChangeReason /*reason*/, double /*time*/) {
    return kOfxStatReplyDefault;
  }
  virtual OfxStatus beginInstanceChanged(ImageEffect&, ActionArgs&) {
    return kOfxStatReplyDefault;
  }
  virtual OfxStatus endInstanceChanged(ImageEffect&, ActionArgs&) {
    return kOfxStatReplyDefault;
  }
  virtual OfxStatus purgeCaches(ImageEffect&) { return kOfxStatReplyDefault; }
  virtual OfxStatus syncPrivateData(ImageEffect&) { return kOfxStatReplyDefault; }
  virtual OfxStatus beginInstanceEdit(ImageEffect&) { return kOfxStatReplyDefault; }
  virtual OfxStatus endInstanceEdit(ImageEffect&) { return kOfxStatReplyDefault; }
  virtual OfxStatus getRegionOfDefinition(ImageEffect&, ActionArgs&, ActionArgs&) {
    return kOfxStatReplyDefault;
  }
  virtual OfxStatus getRegionsOfInterest(ImageEffect&, ActionArgs&, ActionArgs&) {
    return kOfxStatReplyDefault;
  }
  virtual OfxStatus getFramesNeeded(ImageEffect&, ActionArgs&, ActionArgs&) {
    return kOfxStatReplyDefault;
  }
  virtual OfxStatus getClipPreferences(ImageEffect&, ActionArgs&) {
    return kOfxStatReplyDefault;
  }
  virtual OfxStatus isIdentity(ImageEffect&, ActionArgs&, ActionArgs&) {
    return kOfxStatReplyDefault;
  }
  virtual OfxStatus render(ImageEffect&, ActionArgs&) { return kOfxStatReplyDefault; }
  virtual OfxStatus beginSequenceRender(ImageEffect&, ActionArgs&) {
    return kOfxStatReplyDefault;
  }
  virtual OfxStatus endSequenceRender(ImageEffect&, ActionArgs&) {
    return kOfxStatReplyDefault;
  }
  virtual OfxStatus getTimeDomain(ImageEffect&, ActionArgs&) {
    return kOfxStatReplyDefault;
  }
  virtual OfxStatus getOutputColourspace(ImageEffect&, ActionArgs&, ActionArgs&) {
    return kOfxStatReplyDefault;
  }
  // The dialog action does not refer to an effect. Its handle is the pointer
  // that the plugin passed to the dialog suite's RequestDialog.
  virtual OfxStatus dialog(void*) { return kOfxStatReplyDefault; }

  // Receives every action that has no virtual above: the OpenGL context actions
  // (kOfxActionOpenGLContextAttached and kOfxActionOpenGLContextDetached), an
  // action specific to the host, or an action added to OpenFX after this code
  // was written. The meaning of the handle and the argument sets depends on the
  // action, so they arrive exactly as the host passed them.
  virtual OfxStatus otherAction(const char* /*action*/, const void* /*handle*/,
                                OfxPropertySetHandle /*inArgs*/,
                                OfxPropertySetHandle /*outArgs*/) {
    return kOfxStatReplyDefault;
  }

 private:
  // One entry per action on an effect, each with a thunk that calls the action's
  // virtual with the arguments that virtual takes. The name is matched before
  // anything else is done with the handle, because the handle is an effect only
  // for these actions. The handle of kOfxActionDialog is the plugin's own
  // RequestDialog user data, and an action that goes to otherAction() may pass
  // anything at all.
  using ActionThunk = OfxStatus (*)(ImageEffectPlugin&, ImageEffect&, ActionArgs&,
                                    ActionArgs&);

  static ActionThunk findEffectAction(std::string_view name) {
    struct Entry {
      std::string_view name;
      ActionThunk thunk;
    };
    static constexpr Entry kActions[] = {
        {kOfxActionDescribe, [](ImageEffectPlugin& self, ImageEffect& effect, ActionArgs&,
                                ActionArgs&) { return self.describe(effect); }},
        {kOfxImageEffectActionDescribeInContext,
         [](ImageEffectPlugin& self, ImageEffect& effect, ActionArgs& in, ActionArgs&) {
           // A copy, because the plugin's own suite calls may end the host's string.
           const std::string context(
               in.as<propsets::ImageEffectActionDescribeInContext_InArgs>().context());
           return self.describeInContext(effect, context);
         }},
        {kOfxActionCreateInstance,
         [](ImageEffectPlugin& self, ImageEffect& effect, ActionArgs&, ActionArgs&) {
           return self.create(effect);
         }},
        {kOfxActionDestroyInstance,
         [](ImageEffectPlugin& self, ImageEffect& effect, ActionArgs&, ActionArgs&) {
           return self.destroy(effect);
         }},
        {kOfxActionInstanceChanged,
         [](ImageEffectPlugin& self, ImageEffect& effect, ActionArgs& in, ActionArgs&) {
           return self.instanceChanged(effect, in);
         }},
        {kOfxActionBeginInstanceChanged,
         [](ImageEffectPlugin& self, ImageEffect& effect, ActionArgs& in, ActionArgs&) {
           return self.beginInstanceChanged(effect, in);
         }},
        {kOfxActionEndInstanceChanged,
         [](ImageEffectPlugin& self, ImageEffect& effect, ActionArgs& in, ActionArgs&) {
           return self.endInstanceChanged(effect, in);
         }},
        {kOfxActionPurgeCaches,
         [](ImageEffectPlugin& self, ImageEffect& effect, ActionArgs&, ActionArgs&) {
           return self.purgeCaches(effect);
         }},
        {kOfxActionSyncPrivateData,
         [](ImageEffectPlugin& self, ImageEffect& effect, ActionArgs&, ActionArgs&) {
           return self.syncPrivateData(effect);
         }},
        {kOfxActionBeginInstanceEdit,
         [](ImageEffectPlugin& self, ImageEffect& effect, ActionArgs&, ActionArgs&) {
           return self.beginInstanceEdit(effect);
         }},
        {kOfxActionEndInstanceEdit,
         [](ImageEffectPlugin& self, ImageEffect& effect, ActionArgs&, ActionArgs&) {
           return self.endInstanceEdit(effect);
         }},
        {kOfxImageEffectActionGetRegionOfDefinition,
         [](ImageEffectPlugin& self, ImageEffect& effect, ActionArgs& in,
            ActionArgs& out) { return self.getRegionOfDefinition(effect, in, out); }},
        {kOfxImageEffectActionGetRegionsOfInterest,
         [](ImageEffectPlugin& self, ImageEffect& effect, ActionArgs& in,
            ActionArgs& out) { return self.getRegionsOfInterest(effect, in, out); }},
        {kOfxImageEffectActionGetFramesNeeded,
         [](ImageEffectPlugin& self, ImageEffect& effect, ActionArgs& in,
            ActionArgs& out) { return self.getFramesNeeded(effect, in, out); }},
        {kOfxImageEffectActionGetClipPreferences,
         [](ImageEffectPlugin& self, ImageEffect& effect, ActionArgs&, ActionArgs& out) {
           return self.getClipPreferences(effect, out);
         }},
        {kOfxImageEffectActionIsIdentity,
         [](ImageEffectPlugin& self, ImageEffect& effect, ActionArgs& in,
            ActionArgs& out) { return self.isIdentity(effect, in, out); }},
        {kOfxImageEffectActionRender,
         [](ImageEffectPlugin& self, ImageEffect& effect, ActionArgs& in, ActionArgs&) {
           return self.render(effect, in);
         }},
        {kOfxImageEffectActionBeginSequenceRender,
         [](ImageEffectPlugin& self, ImageEffect& effect, ActionArgs& in, ActionArgs&) {
           return self.beginSequenceRender(effect, in);
         }},
        {kOfxImageEffectActionEndSequenceRender,
         [](ImageEffectPlugin& self, ImageEffect& effect, ActionArgs& in, ActionArgs&) {
           return self.endSequenceRender(effect, in);
         }},
        {kOfxImageEffectActionGetTimeDomain,
         [](ImageEffectPlugin& self, ImageEffect& effect, ActionArgs&, ActionArgs& out) {
           return self.getTimeDomain(effect, out);
         }},
        {kOfxImageEffectActionGetOutputColourspace,
         [](ImageEffectPlugin& self, ImageEffect& effect, ActionArgs& in,
            ActionArgs& out) { return self.getOutputColourspace(effect, in, out); }},
    };
    for (const Entry& entry : kActions)
      if (entry.name == name)
        return entry.thunk;
    return nullptr;
  }

  // Make and delete an instance's state, for ImageEffectPluginWithState.
  virtual void makeState(ImageEffect&) {}
  virtual void deleteState(ImageEffect&) {}

  // createInstance(), with the instance's state made before it, and deleted
  // again if it fails.
  OfxStatus create(ImageEffect& effect) {
    makeState(effect);
    OfxStatus status = kOfxStatFailed;
    try {
      status = createInstance(effect);
    } catch (...) {
      deleteState(effect);
      throw;
    }
    if (status != kOfxStatOK && status != kOfxStatReplyDefault)
      deleteState(effect);
    return status;
  }

  // destroyInstance(), with the instance's state deleted after it, whatever it
  // does.
  OfxStatus destroy(ImageEffect& effect) {
    OfxStatus status = kOfxStatFailed;
    try {
      status = destroyInstance(effect);
    } catch (...) {
      deleteState(effect);
      throw;
    }
    deleteState(effect);
    return status;
  }

  OfxStatus dispatchAction(const char* action, const void* handle,
                           OfxPropertySetHandle inArgs, OfxPropertySetHandle outArgs) {
    const std::string_view name(action);

    if (name == kOfxActionLoad) {
      OfxStatus status = fetchSuites(host_);
      return status == kOfxStatOK ? load() : status;
    }
    if (name == kOfxActionUnload)
      return unload();
    if (name == kOfxActionDialog)
      return dialog(const_cast<void*>(handle));

    const ActionThunk thunk = findEffectAction(name);
    if (!thunk)
      return otherAction(action, handle, inArgs, outArgs);
    if (!handle)
      return kOfxStatReplyDefault;

    ImageEffect effect(static_cast<OfxImageEffectHandle>(const_cast<void*>(handle)),
                       suites_);
    ActionArgs in(inArgs, suites_);
    ActionArgs out(outArgs, suites_);
    return thunk(*this, effect, in, out);
  }

  OfxHost* host_{nullptr};
  SuiteContainer suites_;
};

// An ImageEffectPlugin whose instances each keep a State between actions. The
// dispatcher makes one before createInstance(), from the ImageEffect if State
// has such a constructor, else by default, keeps it in the instance's
// kOfxPropInstanceData, and deletes it after destroyInstance(), or after a
// createInstance() that fails. state(effect) returns it:
//
//   struct Cache { std::vector<float> table; };
//   class MyPlugin : public ImageEffectPluginWithState<Cache> {
//     OfxStatus render(ImageEffect& effect, ActionArgs& in) override {
//       const std::vector<float>& table = state(effect).table;
//       ...
//
// The plugin leaves kOfxPropInstanceData alone. A host may run actions on one
// instance on several threads at once, render in particular, so a State that
// changes after createInstance() needs its own locking.
template <class State>
class ImageEffectPluginWithState : public ImageEffectPlugin {
 public:
  // The state of an effect instance. Throws OfxException with
  // kOfxStatErrBadHandle if the effect has none, as a descriptor has none.
  static State& state(const ImageEffect& effect) {
    auto* const state = static_cast<State*>(effect.instance().soft().instanceData());
    if (!state)
      throw OfxException(kOfxStatErrBadHandle, "the effect has no instance state");
    return *state;
  }

 private:
  void makeState(ImageEffect& effect) final {
    if constexpr (std::is_constructible_v<State, ImageEffect&>)
      effect.instance().setInstanceData(new State(effect));
    else
      effect.instance().setInstanceData(new State());
  }
  void deleteState(ImageEffect& effect) final {
    delete static_cast<State*>(effect.instance().soft().instanceData());
    effect.instance().setInstanceData(nullptr);
  }
};

// The OfxPlugin struct and its C trampolines, for a binary that holds one plugin
// (PluginEntries below handles several). PluginT must derive from
// ImageEffectPlugin and define kIdentifier.
//
// The plugin is constructed on first use, inside one of the trampolines, so its
// constructor may throw. The trampolines catch that exception as they catch
// everything else. setHost has no status to return, so a failure in setHost is
// logged and kept as a status: kOfxStatErrFatal, or an OfxException's code. The
// main entry returns that status from every action until a later setHost
// succeeds in constructing the plugin.
template <class PluginT>
struct PluginEntry {
  static PluginT& plugin() {
    static PluginT instance;
    return instance;
  }

  static constexpr int numberOfPlugins() noexcept { return 1; }

  static OfxPlugin* get(int nth) noexcept {
    static OfxPlugin descriptor = {kOfxImageEffectPluginApi,
                                   1,
                                   PluginT::kIdentifier,
                                   PluginT::kVersionMajor,
                                   PluginT::kVersionMinor,
                                   setHost,
                                   mainEntry};
    return nth == 0 ? &descriptor : nullptr;
  }

 private:
  static void setHost(OfxHost* host) noexcept {
    try {
      plugin().setHost(host);
      setHostStatus_ = kOfxStatOK;
    } catch (...) {
      logCurrentException("setHost: constructing {}", PluginT::kIdentifier);
      setHostStatus_ = statusFromCurrentException(kOfxStatErrFatal);
    }
  }

  static OfxStatus mainEntry(const char* action, const void* handle,
                             OfxPropertySetHandle inArgs,
                             OfxPropertySetHandle outArgs) noexcept {
    if (setHostStatus_ != kOfxStatOK)
      return setHostStatus_;
    return callAtCBoundary(
        [&] { return plugin().dispatch(action, handle, inArgs, outArgs); },
        kOfxStatErrFatal);
  }

  // kOfxStatOK, or the status for the exception thrown while setHost was
  // constructing the plugin.
  static inline OfxStatus setHostStatus_ = kOfxStatOK;
};

// The OfxPlugin structs for a binary that holds several plugins, one struct per
// class, with get(nth) returning them in the order listed. Each struct is the
// one that PluginEntry builds for that class, so each plugin has its own
// instance (PluginEntry<PluginT>::plugin()), setHost and main entry.
template <class... Plugins>
struct PluginEntries {
  static_assert(sizeof...(Plugins) > 0, "a binary holds at least one plugin");

  static constexpr int numberOfPlugins() noexcept {
    return static_cast<int>(sizeof...(Plugins));
  }

  static OfxPlugin* get(int nth) noexcept {
    static OfxPlugin* const kPlugins[] = {PluginEntry<Plugins>::get(0)...};
    return nth >= 0 && nth < numberOfPlugins() ? kPlugins[nth] : nullptr;
  }
};

}  // namespace openfx::plugin
