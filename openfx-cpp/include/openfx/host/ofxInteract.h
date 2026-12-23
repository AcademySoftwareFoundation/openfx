// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause
#pragma once

// The host side of interacts: the objects behind OfxInteractHandle, the
// overlay lifecycle and the event drivers, plus an OfxInteractSuiteV1
// implemented on those objects.
//
// An overlay interact belongs to an image effect. The plugin puts the
// overlay's entry point on its effect descriptor
// (kOfxImageEffectPluginPropOverlayInteractV2, or V1 for an OpenGL overlay).
// The host drives the overlay through that entry point, not through the
// plugin's main entry point. The host describes one InteractDescriptor for each
// effect descriptor. For each effect instance, the host creates one
// InteractInstance, drives it with draw and pen/key/focus events, and destroys
// it before the effect instance.
//
// A plugin draws through the DrawContext that a host implements (host/
// ofxDrawSuiteHost.h). A real host renders the drawing, while a host with no
// display can still record what the plugin would have drawn.

#include <ofxCore.h>
#include <ofxDrawSuite.h>
#include <ofxImageEffect.h>
#include <ofxInteract.h>
#include <ofxKeySyms.h>

#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "openfx/host/ofxDrawSuiteHost.h"
#include "openfx/host/ofxEffect.h"
#include "openfx/host/ofxPropSetAccessors.h"
#include "openfx/host/ofxPropertySet.h"
#include "openfx/ofxExceptions.h"
#include "openfx/ofxLog.h"
#include "openfx/ofxStatusStrings.h"

namespace openfx::host {

// What an OfxInteractHandle points to: an interact descriptor or an instance.
// A plugin receives both kinds of handle, since it calls interactGetPropertySet
// on a descriptor during Describe and on an instance after that. So descriptors
// and instances share a base class, as EffectDescriptor and EffectInstance do.
class InteractBase {
 public:
  virtual ~InteractBase() = default;

  InteractBase(const InteractBase&) = delete;
  InteractBase& operator=(const InteractBase&) = delete;

  virtual bool isInstance() const = 0;

  PropertySet& props() { return props_; }
  const PropertySet& props() const { return props_; }

  OfxInteractHandle handle() const {
    return reinterpret_cast<OfxInteractHandle>(const_cast<InteractBase*>(this));
  }
  static InteractBase* from(OfxInteractHandle h) {
    return reinterpret_cast<InteractBase*>(h);
  }

 protected:
  InteractBase() = default;

  PropertySet props_;
};

// The overlay entry point that a plugin put on its effect descriptor: the OFX
// 1.5 Draw-suite overlay if the plugin declared one, otherwise the OpenGL
// overlay. Returns null if the effect has no overlay at all, whether or not the
// descriptor has either property. A context descriptor inherits the property
// from the global descriptor, so the caller may pass either descriptor.
inline OfxPluginEntryPoint* overlayEntryPoint(EffectDescriptor& effect,
                                              bool* usesDrawSuite = nullptr) {
  const auto desc =
      propsets::EffectDescriptor(effect.props().handle(), PropertySet::hostSuite())
          .soft();
  void* entry = desc.overlayInteractV2();
  if (usesDrawSuite)
    *usesDrawSuite = entry != nullptr;
  if (!entry)
    entry = desc.overlayInteractV1();
  return reinterpret_cast<OfxPluginEntryPoint*>(entry);
}

// The result of the interact's Describe action: the plugin's overlay entry
// point, and the "InteractDescriptor" property set that the host writes.
class InteractDescriptor : public InteractBase {
 public:
  // entry is the effect descriptor's overlay entry point; see
  // overlayEntryPoint() above.
  InteractDescriptor(Plugin& plugin, OfxPluginEntryPoint* entry, bool usesDrawSuite)
      : plugin_(plugin), entry_(entry), drawSuite_(usesDrawSuite) {
    if (!entry_)
      throw std::runtime_error(plugin.id() + ": interact with no entry point");
    props_ = PropertySet("InteractDescriptor");
    // The specification has the host write two properties here, describing the
    // frame buffer that the interact draws into. These values are a plain
    // overlay's: 8 bits per component with no alpha. A host with a different
    // buffer sets these properties again through accessor().
    accessor().setBitDepth(8).setHasAlpha(false);
  }

  bool isInstance() const override { return false; }

  Plugin& plugin() const { return plugin_; }
  OfxPluginEntryPoint* entryPoint() const { return entry_; }
  // Whether the overlay was declared through kOfxImageEffectPluginPropOverlayInteractV2
  // and so must draw through the Draw suite.
  bool usesDrawSuite() const { return drawSuite_; }

  propsets::InteractDescriptor accessor() {
    return propsets::InteractDescriptor(props_.handle(), PropertySet::hostSuite());
  }

  // Sends one action to this interact's entry point. The action is logged like
  // an effect action, and a crash inside the action is attributed to the plugin
  // the same way.
  OfxStatus call(const char* action, InteractBase& on, PropertySet* inArgs) {
    const OfxStatus s =
        Plugin::callEntry(entry_, plugin_.ofxPlugin()->pluginIdentifier, action,
                          on.handle(), inArgs ? inArgs->handle() : nullptr, nullptr);
    Logger::debug("interact {} -> {}", action, ofxStatusToString(s));
    return s;
  }

  // kOfxActionDescribe, once per effect descriptor.
  OfxStatus describe() { return call(kOfxActionDescribe, *this, nullptr); }

 private:
  Plugin& plugin_;
  OfxPluginEntryPoint* entry_;
  bool drawSuite_;
};

// Returns the overlay of an effect descriptor, described and ready for creating
// instances, or null if the plugin declared no overlay. If the plugin fails to
// describe the overlay it declared, this throws openfx::OfxException with the
// status as its code().
inline std::unique_ptr<InteractDescriptor> describeOverlay(Plugin& plugin,
                                                           EffectDescriptor& effect) {
  bool drawSuite = false;
  OfxPluginEntryPoint* entry = overlayEntryPoint(effect, &drawSuite);
  if (!entry)
    return nullptr;
  auto overlay = std::make_unique<InteractDescriptor>(plugin, entry, drawSuite);
  requireSuccess(overlay->describe(), plugin.id() + ": overlay describe failed");
  return overlay;
}

// One live overlay: the "InteractInstance" property set, whose parent is the
// descriptor's property set, and the actions the host sends to the overlay. The
// view that the overlay is drawn in (viewport size, pixel scale, background and
// suggested colour) is stored here and sent with every action, as the
// specification requires the host to supply it.
class InteractInstance : public InteractBase {
 public:
  InteractInstance(InteractDescriptor& descriptor, EffectInstance& effect)
      : desc_(descriptor), effect_(effect) {
    props_ = PropertySet("InteractInstance", &descriptor.props());
    accessor().setEffectInstance(reinterpret_cast<void*>(effect.handle()));
    writeView();
  }

  ~InteractInstance() override { destroy(); }

  bool isInstance() const override { return true; }

  InteractDescriptor& descriptor() const { return desc_; }
  EffectInstance& effect() const { return effect_; }

  propsets::InteractInstance accessor() {
    return propsets::InteractInstance(props_.handle(), PropertySet::hostSuite());
  }

  // --- The view the overlay is drawn in ------------------------------------

  // size is the viewport in screen pixels, and pixelScale is the size of one
  // screen pixel in the interact's canonical projection.
  void setViewport(OfxPointI size, OfxPointD pixelScale) {
    viewportSize_ = size;
    pixelScale_ = pixelScale;
    writeView();
  }
  void setBackgroundColour(const OfxRGBColourD& c) {
    background_ = c;
    writeView();
  }
  // The colour the host suggests for drawing overlays. It starts as std::nullopt, for
  // a host that doesn't suggest one. A plugin that reads the property then gets
  // kOfxStatReplyDefault.
  void setSuggestedColour(const std::optional<OfxRGBColourD>& c) {
    suggested_ = c;
    writeView();
  }
  // The frame and the render scale every action reports.
  void setTime(OfxTime time) { time_ = time; }
  void setRenderScale(OfxPointD scale) { renderScale_ = scale; }

  OfxPointI viewportSize() const { return viewportSize_; }
  OfxPointD pixelScale() const { return pixelScale_; }
  const OfxRGBColourD& backgroundColour() const { return background_; }
  const std::optional<OfxRGBColourD>& suggestedColour() const { return suggested_; }
  OfxTime time() const { return time_; }

  // The parameters that the plugin slaved this interact to. A change to any of
  // these parameters means the host should redraw. The plugin sets this
  // property on the instance, and the host reads it through the instance, so a
  // value left on the descriptor is seen too.
  std::vector<std::string> slaveToParams() const {
    std::vector<std::string> out;
    for (auto& name : props_.getStrings(kOfxInteractPropSlaveToParam))
      if (!name.empty())
        out.push_back(std::move(name));
    return out;
  }

  // Requests from the plugin through the interact suite, called by
  // interactRedraw and interactSwapBuffers below. A host with a real viewport
  // overrides these functions to actually redraw and swap buffers. The base
  // class does nothing, since a host is not required to act on either request
  // immediately. Either function may throw. The suite entry point catches the
  // exception and returns a status to the plugin instead: the code of an
  // openfx::OfxException, kOfxStatErrMemory for std::bad_alloc, and
  // kOfxStatFailed for anything else.
  virtual void redrawRequested() {}
  virtual void buffersSwapped() {}

  // --- The lifecycle -------------------------------------------------------

  // kOfxActionCreateInstance.
  OfxStatus create() {
    OfxStatus s = send(kOfxActionCreateInstance, nullptr);
    created_ = actionSucceeded(s);
    return s;
  }

  // Sends kOfxActionDestroyInstance, once. Destructors run this function, so
  // any exception from the action is logged and stops here.
  void destroy() noexcept {
    if (!created_)
      return;
    created_ = false;
    try {
      send(kOfxActionDestroyInstance, nullptr);
    } catch (...) {
      logCurrentException("destroy interact instance");
    }
  }

  // --- The events ----------------------------------------------------------

  // Sends kOfxInteractActionDraw. The draw context is open only during this
  // action. If a plugin keeps the context and draws later, its calls fail, as
  // the specification requires.
  OfxStatus draw(DrawContext& context) {
    PropertySet in = inArgs(kOfxInteractActionDraw);
    propsets::InteractActionDraw_InArgs args(in.handle(), PropertySet::hostSuite());
    args.setDrawContext(reinterpret_cast<void*>(context.handle()));
    struct Open {  // closed again however the action ends
      explicit Open(DrawContext& c) : context(c) { context.open(); }
      ~Open() { context.close(); }
      Open(const Open&) = delete;
      Open& operator=(const Open&) = delete;
      DrawContext& context;
    } open(context);
    return send(kOfxInteractActionDraw, &in);
  }

  OfxStatus penDown(OfxPointD position, OfxPointI viewportPosition, double pressure) {
    return pen(kOfxInteractActionPenDown, position, viewportPosition, pressure);
  }
  OfxStatus penMotion(OfxPointD position, OfxPointI viewportPosition, double pressure) {
    return pen(kOfxInteractActionPenMotion, position, viewportPosition, pressure);
  }
  OfxStatus penUp(OfxPointD position, OfxPointI viewportPosition, double pressure) {
    return pen(kOfxInteractActionPenUp, position, viewportPosition, pressure);
  }

  OfxStatus keyDown(int keySym, const std::string& keyString) {
    return key(kOfxInteractActionKeyDown, keySym, keyString);
  }
  OfxStatus keyUp(int keySym, const std::string& keyString) {
    return key(kOfxInteractActionKeyUp, keySym, keyString);
  }
  OfxStatus keyRepeat(int keySym, const std::string& keyString) {
    return key(kOfxInteractActionKeyRepeat, keySym, keyString);
  }

  OfxStatus gainFocus() {
    PropertySet in = inArgs(kOfxInteractActionGainFocus);
    return send(kOfxInteractActionGainFocus, &in);
  }
  OfxStatus loseFocus() {
    PropertySet in = inArgs(kOfxInteractActionLoseFocus);
    return send(kOfxInteractActionLoseFocus, &in);
  }

 protected:
  // Called before and after every action this instance sends, like
  // EffectInstance::beforeAction() and afterAction() for an effect. inArgs is the
  // action's property set, or null for CreateInstance and DestroyInstance. Interact
  // actions have no out-args. InteractDescriptor::call() doesn't call these. If this
  // class's destructor sends DestroyInstance, it calls these base versions, unless a
  // derived destructor calls destroy() first.
  virtual void beforeAction(const char* /*action*/, PropertySet* /*inArgs*/) {}
  virtual void afterAction(const char* /*action*/, PropertySet* /*inArgs*/,
                           OfxStatus /*status*/) {}

 private:
  OfxStatus send(const char* action, PropertySet* in) {
    beforeAction(action, in);
    const OfxStatus status = desc_.call(action, *this, in);
    afterAction(action, in, status);
    return status;
  }

  // The in-args of an interact action: the effect, the time, the render scale
  // and the view.
  PropertySet inArgs(const char* action) const {
    PropertySet in = PropertySet::forAction(action, "inArgs");
    in.set(kOfxPropEffectInstance, 0, reinterpret_cast<void*>(effect_.handle()));
    in.set(kOfxPropTime, 0, time_);
    in.set(kOfxImageEffectPropRenderScale, 0, renderScale_.x);
    in.set(kOfxImageEffectPropRenderScale, 1, renderScale_.y);
    // The key actions don't have the pixel scale or the background colour.
    if (in.has(kOfxInteractPropPixelScale)) {
      in.set(kOfxInteractPropPixelScale, 0, pixelScale_.x);
      in.set(kOfxInteractPropPixelScale, 1, pixelScale_.y);
    }
    if (in.has(kOfxInteractPropBackgroundColour)) {
      in.set(kOfxInteractPropBackgroundColour, 0, background_.r);
      in.set(kOfxInteractPropBackgroundColour, 1, background_.g);
      in.set(kOfxInteractPropBackgroundColour, 2, background_.b);
    }
    return in;
  }

  OfxStatus pen(const char* action, OfxPointD position, OfxPointI viewportPosition,
                double pressure) {
    PropertySet in = inArgs(action);
    in.set(kOfxInteractPropPenPosition, 0, position.x);
    in.set(kOfxInteractPropPenPosition, 1, position.y);
    in.set(kOfxInteractPropPenViewportPosition, 0, viewportPosition.x);
    in.set(kOfxInteractPropPenViewportPosition, 1, viewportPosition.y);
    in.set(kOfxInteractPropPenPressure, 0, pressure);
    return send(action, &in);
  }

  OfxStatus key(const char* action, int keySym, const std::string& keyString) {
    PropertySet in = inArgs(action);
    in.set(kOfxPropKeySym, 0, keySym);
    in.set(kOfxPropKeyString, 0, keyString.c_str());
    return send(action, &in);
  }

  // Writes the view to the instance's own property set. This includes
  // kOfxInteractPropViewportSize, which was removed from the API in OFX 1.4 (it is now
  // in ofxOld.h) and isn't in the InteractInstance property set. Plugins built with
  // OFX 1.3 and earlier still read it. The property set creates it when it is first
  // written.
  void writeView() {
    props_.set(kOfxInteractPropViewportSize, 0, viewportSize_.x);
    props_.set(kOfxInteractPropViewportSize, 1, viewportSize_.y);
    accessor().setPixelScale(pixelScale_).setBackgroundColour(background_);
    if (suggested_)
      accessor().setSuggestedColour(*suggested_);
    else
      props_.refuseReads(kOfxInteractPropSuggestedColour, kOfxStatReplyDefault);
  }

  InteractDescriptor& desc_;
  EffectInstance& effect_;
  OfxPointI viewportSize_{0, 0};
  OfxPointD pixelScale_{1, 1};
  OfxRGBColourD background_{0, 0, 0};
  std::optional<OfxRGBColourD> suggested_;
  OfxTime time_ = 0;
  OfxPointD renderScale_{1, 1};
  bool created_ = false;
};

// ---------------------------------------------------------------------------
// OfxInteractSuiteV1
// ---------------------------------------------------------------------------

namespace detail {

inline InteractInstance* asInteractInstance(OfxInteractHandle handle) {
  InteractBase* interact = InteractBase::from(handle);
  return interact && interact->isInstance() ? static_cast<InteractInstance*>(interact)
                                            : nullptr;
}

// Every entry point runs through callAtCBoundary, so that an exception from
// the host's InteractInstance hooks reaches the plugin as a status.

// A host with a real viewport swaps its double buffer here. The base
// InteractInstance does nothing, so a host that needs to swap buffers
// overrides buffersSwapped().
inline OfxStatus interactSwapBuffers(OfxInteractHandle handle) noexcept {
  return callAtCBoundary([&] {
    InteractInstance* instance = asInteractInstance(handle);
    if (!instance)
      return kOfxStatErrBadHandle;
    instance->buffersSwapped();
    return kOfxStatOK;
  });
}

// Likewise for a redraw request: a host that redraws when the plugin asks for
// it overrides redrawRequested().
inline OfxStatus interactRedraw(OfxInteractHandle handle) noexcept {
  return callAtCBoundary([&] {
    InteractInstance* instance = asInteractInstance(handle);
    if (!instance)
      return kOfxStatErrBadHandle;
    instance->redrawRequested();
    return kOfxStatOK;
  });
}

inline OfxStatus interactGetPropertySet(OfxInteractHandle handle,
                                        OfxPropertySetHandle* props) noexcept {
  return callAtCBoundary([&] {
    InteractBase* interact = InteractBase::from(handle);
    if (!interact || !props)
      return kOfxStatErrBadHandle;
    *props = interact->props().handle();
    return kOfxStatOK;
  });
}

}  // namespace detail

inline const OfxInteractSuiteV1* interactSuite() {
  static const OfxInteractSuiteV1 kSuite = {detail::interactSwapBuffers,
                                            detail::interactRedraw,
                                            detail::interactGetPropertySet};
  return &kSuite;
}

}  // namespace openfx::host
