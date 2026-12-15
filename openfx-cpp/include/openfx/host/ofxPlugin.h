// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <ofxCore.h>
#include <ofxImageEffect.h>

#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "openfx/host/ofxHost.h"
#include "openfx/host/ofxPluginBinary.h"
#include "openfx/host/ofxStringLifetime.h"
#include "openfx/ofxExceptions.h"
#include "openfx/ofxLog.h"
#include "openfx/ofxStatusStrings.h"
#include "openfx/ofxVisibility.h"

OPENFX_HIDDEN_BEGIN

namespace openfx::host {

class EffectDescriptor;

// An action that returned kOfxStatReplyDefault did nothing and left the default
// behaviour to the host, so that status and kOfxStatOK both mean the call was
// handled.
inline bool actionSucceeded(OfxStatus status) {
  return status == kOfxStatOK || status == kOfxStatReplyDefault;
}

// For a host that cannot continue after an action fails. Unless the status is
// a success, throws openfx::OfxException with the status as its code(). `what`
// describes what failed.
inline void requireSuccess(OfxStatus status, std::string_view what) {
  if (!actionSucceeded(status))
    throw OfxException(status, std::string(what));
}

// One image effect plugin of a PluginBinary, driven through its main entry point.
class Plugin {
 public:
  Plugin(OfxPlugin* plugin, const PluginBinary& binary)
      : Plugin(plugin, binary.bundlePath()) {}

  // A plugin with no binary behind it, such as a plugin linked into the host
  // itself, or a stub in a test. kOfxPluginPropFilePath reports bundlePath.
  Plugin(OfxPlugin* plugin, std::filesystem::path bundlePath)
      : plugin_(plugin), bundlePath_(std::move(bundlePath)) {}

  // A destructor must not throw, so any exception from the Unload action is
  // logged and stops here.
  ~Plugin() {
    try {
      unload();
    } catch (...) {
      logCurrentException("{}: unload", plugin_->pluginIdentifier);
    }
  }

  Plugin(const Plugin&) = delete;
  Plugin& operator=(const Plugin&) = delete;

  std::string id() const { return plugin_->pluginIdentifier; }
  int versionMajor() const { return plugin_->pluginVersionMajor; }
  int versionMinor() const { return plugin_->pluginVersionMinor; }
  const std::filesystem::path& bundlePath() const { return bundlePath_; }
  bool isImageEffect() const {
    return std::strcmp(plugin_->pluginApi, kOfxImageEffectPluginApi) == 0;
  }
  OfxPlugin* ofxPlugin() const { return plugin_; }

  // Sends one action straight to the plugin's main entry point. For an
  // instance's actions, this bypasses the bookkeeping that
  // EffectInstance::action() does: the instance's action hooks, and its record
  // of whether the plugin created the instance.
  OfxStatus call(const char* action, const void* handle, OfxPropertySetHandle inArgs,
                 OfxPropertySetHandle outArgs) {
    const OfxStatus s = callEntry(plugin_->mainEntry, plugin_->pluginIdentifier, action,
                                  handle, inArgs, outArgs);
    Logger::debug("{} -> {}", action, ofxStatusToString(s));
    return s;
  }

  // Makes one call into a plugin through any of its entry points. The call
  // counts as an entry call for the string lifetimes, and is recorded as this
  // thread's current action.
  static OfxStatus callEntry(OfxPluginEntryPoint* entry, const char* plugin,
                             const char* action, const void* handle,
                             OfxPropertySetHandle inArgs, OfxPropertySetHandle outArgs) {
    const char* outerAction = currentAction;
    const char* outerPlugin = currentPlugin;
    currentAction = action;
    currentPlugin = plugin;
    OfxStatus s;
    {
      Strings::EntryCall call;
      s = entry(action, handle, inArgs, outArgs);
    }
    currentAction = outerAction;
    currentPlugin = outerPlugin;
    return s;
  }

  // The plugin and action that this thread is inside (the innermost, if calls
  // are nested), or null outside any call. These exist so that a signal
  // handler, which runs on the faulting thread, can attribute a crash to the
  // plugin. Nothing else in a host's state can safely be read from a signal
  // handler.
  static inline thread_local const char* volatile currentAction = nullptr;
  static inline thread_local const char* volatile currentPlugin = nullptr;

  // Calls setHost and kOfxActionLoad, once. The OfxHost comes from a Host,
  // through load(Host&), or is one that a host filled in itself. The plugin may
  // keep the OfxHost until the plugin is unloaded. A failed Load throws
  // openfx::OfxException.
  void load(OfxHost* host) {
    if (loaded_)
      return;
    {
      Strings::EntryCall entry;
      plugin_->setHost(host);
    }
    requireSuccess(call(kOfxActionLoad, nullptr, nullptr, nullptr),
                   id() + ": load action failed");
    loaded_ = true;
  }
  void load(Host& host) { load(host.ofx()); }

  // kOfxActionUnload, if loaded.
  void unload() {
    if (!loaded_)
      return;
    call(kOfxActionUnload, nullptr, nullptr, nullptr);
    loaded_ = false;
  }

  bool isLoaded() const { return loaded_; }

  // Runs kOfxActionDescribe. The result lists the contexts that the plugin
  // supports. Defined in ofxEffect.h, where EffectDescriptor is complete. Both
  // describe functions throw openfx::OfxException if their action fails.
  std::unique_ptr<EffectDescriptor> describe();
  // Runs kOfxImageEffectActionDescribeInContext. The result holds the clips and
  // params.
  std::unique_ptr<EffectDescriptor> describeInContext(const EffectDescriptor& global,
                                                      const std::string& context);

 private:
  OfxPlugin* plugin_;
  std::filesystem::path bundlePath_;
  bool loaded_ = false;
};

}  // namespace openfx::host

OPENFX_HIDDEN_END
