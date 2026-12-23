#ifndef _ofxInteract_h_
#define _ofxInteract_h_

#include "ofxCore.h"

// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause


#ifdef __cplusplus
extern "C" {
#endif

/** @file ofxInteract.h
Contains the API for ofx plugin defined GUIs and interaction.
*/

#define kOfxInteractSuite "OfxInteractSuite"


/** @brief Blind declaration of an OFX interactive gui 
*/
typedef struct OfxInteract *OfxInteractHandle;

/**
   \addtogroup PropertiesAll
*/
/*@{*/
/**
   \defgroup PropertiesInteract Interact Property Definitions

These are the list of properties used by the Interact API documented in \ref CustomInteractionPage.
*/
/*@{*/
/** @brief The set of parameters on which a value change will trigger a redraw for an interact.

If the interact is representing the state of some set of OFX parameters, then is will
need to be redrawn if any of those parameters' values change. This multi-dimensional property
links such parameters to the interact.

The interact can be slaved to multiple parameters (setting index 0, then index 1 etc...)
   
   - Valid Values - the name of any parameter associated with this interact.
   @propdef
   type: string
   dimension: N
 */
#define kOfxInteractPropSlaveToParam "OfxInteractPropSlaveToParam"

/** @brief The size of a real screen pixel under the interact's canonical projection.
   
   @propdef
   type: double
   dimension: 2
 */
#define kOfxInteractPropPixelScale "OfxInteractPropPixelScale"



/** @brief The background colour of the application behind an interact instance

The components are in the order red, green then blue.
    
    - Valid Values - from 0 to 1
    @propdef
    type: double
    dimension: 3
 */
#define kOfxInteractPropBackgroundColour "OfxInteractPropBackgroundColour"

/** @brief The suggested colour to draw a widget in an interact, typically for overlays.
 
Some applications allow the user to specify colours of any overlay via a colour picker, this
property represents the value of that colour. Plugins are at liberty to use this or not when
they draw an overlay.

If a host does not support such a colour, it should return kOfxStatReplyDefault
    
    - Valid Values - greater than or equal to 0.0
    @propdef
    type: double
    dimension: 3
*/
#define kOfxInteractPropSuggestedColour "OfxInteractPropSuggestedColour"

/** @brief The position of the pen in an interact.

This value passes the position of the pen into an interact. This is in the interact's canonical coordinates.
   
   @propdef
   type: double
   dimension: 2
 */
#define kOfxInteractPropPenPosition "OfxInteractPropPenPosition"

/** @brief The position of the pen in an interact in viewport coordinates.

This value passes the position of the pen into an interact. This is in the interact's openGL viewport coordinates, with 0,0 being at the bottom left.
   
   @propdef
   type: int
   dimension: 2
 */
#define kOfxInteractPropPenViewportPosition "OfxInteractPropPenViewportPosition"

/** @brief The pressure of the pen in an interact.

This is used to indicate the status of the 'pen' in an interact. If a pen has only two states (eg: a mouse button), these should map to 0.0 and 1.0.
   
   - Valid Values - from 0 (no pressure) to 1 (maximum pressure)
   @propdef
   type: double
   dimension: 1
 */
#define kOfxInteractPropPenPressure "OfxInteractPropPenPressure"

/** @brief Indicates the bits per component in the interact's openGL frame buffer
   
   @propdef
   type: int
   dimension: 1
 */
#define kOfxInteractPropBitDepth "OfxInteractPropBitDepth"

/** @brief Indicates whether the interact's frame buffer has an alpha component or not
   
   - Valid Values - This must be one of
       - 0 indicates no alpha component
       - 1 indicates an alpha component
   @propdef
   type: bool
   dimension: 1
 */
#define kOfxInteractPropHasAlpha "OfxInteractPropHasAlpha"

/** @brief Indicates whether the host passes the state of the keyboard modifiers to the interact actions

   - Valid Values - This must be one of
       - 0 the host does not set ::kOfxInteractPropKeyModifiers
       - 1 the host sets ::kOfxInteractPropKeyModifiers in the inArgs of all the
           interact actions listed there, for all the interacts it creates: image
           effect overlays and, if it supports them, parameter interacts

This is a property of the host descriptor. Hosts that predate it don't set it:
a plug-in must treat a missing property as 0.

A host that sets ::kOfxInteractPropKeyModifiers in the interact actions must
set this property to 1.

The two properties have different roles:
  - In an interact action, a plug-in detects the modifiers by the presence of
    ::kOfxInteractPropKeyModifiers in the inArgs of that action, not by this
    property.
  - This property is for the describe and create instance actions, before any
    interact exists: for example, to choose between a modifier-based and a
    button-based way of switching a tool, or to word the hints of a parameter
    ("Shift+drag to constrain") only when the host passes the modifiers.

   @version added in version 1.6.
   @propdef
   type: bool
   dimension: 1
   introduced: "1.6"
*/
#define kOfxInteractHostPropSupportsKeyModifiers "OfxInteractHostPropSupportsKeyModifiers"

/** @brief The state of the keyboard modifiers (Shift, Control, Alt, Meta) during an interact action

   - Valid Values - a bitwise OR of ::kOfxKeyModifierShift, ::kOfxKeyModifierControl,
     ::kOfxKeyModifierAlt and ::kOfxKeyModifierMeta, or 0 if no modifier is down.
     The other bits are reserved: hosts must set them to 0, and plug-ins must ignore them.

The host sets this read-only property in the inArgs of the following actions:
::kOfxInteractActionDraw, ::kOfxInteractActionPenMotion,
::kOfxInteractActionPenDown, ::kOfxInteractActionPenUp,
::kOfxInteractActionKeyDown, ::kOfxInteractActionKeyUp,
::kOfxInteractActionKeyRepeat, ::kOfxInteractActionGainFocus and
::kOfxInteractActionLoseFocus. It does so for image effect overlay interacts
(::kOfxImageEffectPluginPropOverlayInteractV1 and
::kOfxImageEffectPluginPropOverlayInteractV2) and for parameter interacts
(::kOfxParamPropInteractV1).

Without this property, a plug-in that needs the modifiers (for example, to
constrain a drag with Shift) has to track the key down and key up actions of the
modifier keys. That misses the modifiers that were pressed or released while
the interact did not have the input focus, since the host only sends key actions
to the interact that has the focus.

Meaning of the bits: each bit stands for a logical modifier key, and has the
meaning of the host's key symbols (see ofxKeySyms.h). It is set while a key
that the host would report in ::kOfxPropKeySym with one of the key symbols of
that modifier is down (whether or not the host sends key actions for modifier
keys):
  - ::kOfxKeyModifierShift: Shift, reported as kOfxKey_Shift_L or kOfxKey_Shift_R
  - ::kOfxKeyModifierControl: Control, reported as kOfxKey_Control_L or kOfxKey_Control_R
  - ::kOfxKeyModifierAlt: Alt (Option on macOS), reported as kOfxKey_Alt_L or kOfxKey_Alt_R
  - ::kOfxKeyModifierMeta: Meta, reported as kOfxKey_Meta_L or kOfxKey_Meta_R

So a bit means the same keys as the key symbols a plug-in would otherwise
track. Which physical key a host reports with which key symbol is up to the
host, but a host must set the bits consistently with the key symbols it
reports. For example, on macOS, hosts built with Qt, by default (unless
Qt::AA_MacDontSwapCtrlAndMeta is set), report the Command key as
kOfxKey_Control_L/R and the Control key as kOfxKey_Meta_L/R, so for them
::kOfxKeyModifierControl is set while Command is down. No other key sets a bit:
not the lock keys (kOfxKey_Caps_Lock, kOfxKey_Shift_Lock, kOfxKey_Num_Lock), nor
the keys reported as kOfxKey_Super_L/R or kOfxKey_Hyper_L/R, nor any other key
(e.g. kOfxKey_Mode_switch or kOfxKey_ISO_Level3_Shift).

Value in each action:
  - In the pen actions, it is the state at the time of the pen event.
  - In ::kOfxInteractActionKeyDown, ::kOfxInteractActionKeyUp and
    ::kOfxInteractActionKeyRepeat, it is the state after the event. So on the
    key down of kOfxKey_Shift_L, ::kOfxKeyModifierShift is set, and on its key up
    it is cleared (unless kOfxKey_Shift_R is still down).
  - In ::kOfxInteractActionDraw, ::kOfxInteractActionGainFocus and
    ::kOfxInteractActionLoseFocus, which have no input event, it is the current
    state as known by the host (for example, queried from the windowing system).

Hosts are not required to redraw interacts when only the state of the
modifiers changes. A plug-in whose drawing depends on the modifiers (e.g. a
hint shown while Shift is held) should request a redraw
(OfxInteractSuiteV1::interactRedraw) from its key actions for the modifier keys.

Negotiation and compatibility: a host that doesn't support this property
doesn't set it, so it is missing from the inArgs and propGetInt returns
::kOfxStatErrUnknown. A plug-in that uses this property must check that status
in each action and, if the property is missing, fall back to tracking the
modifier key symbols from the key actions it gets, and reset the tracked state
on ::kOfxInteractActionLoseFocus, as plug-ins did before this property existed.
(Accessors that return a default value when a property is missing, such as the
generated openfx-cpp ones, return 0, which can't be told from "no modifier":
use the status of propGetInt for that.) Plug-ins that ignore this property are
not affected by it: hosts still send the key actions of the modifier keys.

A host that supports it sets it in all the actions and interacts listed above,
and sets ::kOfxInteractHostPropSupportsKeyModifiers to 1 on the host descriptor.

   @version added in version 1.6.
   @propdef
   type: int
   dimension: 1
   introduced: "1.6"
*/
#define kOfxInteractPropKeyModifiers "OfxInteractPropKeyModifiers"

/** @brief Bit of ::kOfxInteractPropKeyModifiers, set while a Shift key (reported as kOfxKey_Shift_L or kOfxKey_Shift_R) is down

   @version added in version 1.6.
*/
#define kOfxKeyModifierShift   0x1

/** @brief Bit of ::kOfxInteractPropKeyModifiers, set while a Control key (reported as kOfxKey_Control_L or kOfxKey_Control_R) is down

For example, hosts built with Qt report the Command key on macOS as
kOfxKey_Control_L/R by default.

   @version added in version 1.6.
*/
#define kOfxKeyModifierControl 0x2

/** @brief Bit of ::kOfxInteractPropKeyModifiers, set while an Alt key (Option on macOS; reported as kOfxKey_Alt_L or kOfxKey_Alt_R) is down

   @version added in version 1.6.
*/
#define kOfxKeyModifierAlt     0x4

/** @brief Bit of ::kOfxInteractPropKeyModifiers, set while a Meta key (reported as kOfxKey_Meta_L or kOfxKey_Meta_R) is down

For example, hosts built with Qt report the Control key on macOS as
kOfxKey_Meta_L/R by default.

   @version added in version 1.6.
*/
#define kOfxKeyModifierMeta    0x8

/*@}*/
/*@}*/

/**
   \addtogroup ActionsAll
*/
/*@{*/
/**
   \defgroup InteractActions Interact Actions

These are the list of actions passed to an interact's entry point function. For more details on how to deal with actions, see \ref InteractActions.
*/
/*@{*/

/** @brief

 This action is the first action passed to an interact. It is
 where an interact defines how it behaves and the resources it needs to
 function.
 If not trapped, the default action is for the host to carry on as normal
 Note that the handle passed in acts as a descriptor for, rather than an
 instance of the interact.

 @param  handle handle to the interact descriptor, cast to an \ref OfxInteractHandle
 @param  inArgs is redundant and is set to NULL
 @param  outArgs is redundant and is set to NULL


 \pre
     - The plugin has been loaded and the effect described.

 @returns
     -  \ref kOfxStatOK the action was trapped and all was well
     -  \ref kOfxStatErrMemory in which case describe may be called again after a memory purge
     -  \ref kOfxStatFailed something was wrong, the host should ignore the interact
     -  \ref kOfxStatErrFatal
 */
#define kOfxActionDescribeInteract kOfxActionDescribe


/** @brief

 This action is the first action passed to an interact instance after its creation.
 It is there to allow a plugin to create any per-instance data structures it may need.

 @param  handle handle to the interact instance, cast to an \ref OfxInteractHandle
 @param  inArgs is redundant and is set to NULL
 @param  outArgs is redundant and is set to NULL


 \pre
     - \ref kOfxActionDescribe has been called on this interact

 \post
     -  the instance pointer will be valid until the \ref kOfxActionDestroyInstance
     action is passed to the plug-in with the same instance handle

 @returns
     -  \ref kOfxStatOK the action was trapped and all was well
     -  \ref kOfxStatReplyDefault the action was ignored, but all was well anyway
     -  \ref kOfxStatErrFatal
     -  \ref kOfxStatErrMemory in which case this may be called again after a memory purge
     -  \ref kOfxStatFailed in which case the host should ignore this interact
 */
#define kOfxActionCreateInstanceInteract kOfxActionCreateInstance

/**@brief

 This action is the last passed to an interact's instance before its
 destruction. It is there to allow a plugin to destroy any per-instance
 data structures it may have created.

 @param handle handle to the interact instance, cast to an \ref OfxInteractHandle
 @param inArgs is redundant and is set to NULL
 @param outArgs is redundant and is set to NULL

 \pre
     - \ref kOfxActionCreateInstance
     has been called on the handle,
     - the instance has not had any of its members destroyed yet

 \post
     -  the instance pointer is no longer valid and any operation on it will be undefined

 @returns
     To some extent, what is returned is moot, a bit like throwing an
     exception in a C++ destructor, so the host should continue destruction
     of the instance regardless
     - \ref kOfxStatOK the action was trapped and all was well
     - \ref kOfxStatReplyDefault the action was ignored as the effect had nothing to do
     - \ref kOfxStatErrFatal
     - \ref kOfxStatFailed something went wrong, but no error code appropriate.
 */
#define kOfxActionDestroyInstanceInteract kOfxActionDestroyInstance

/** @brief

 This action is issued to an interact whenever the host needs the plugin
 to redraw the given interact.

 The interact should either issue OpenGL calls (if the plugin is using
 OverlayInteractV1) to draw itself, or use DrawSuite calls (if using
 OverlayInteractV2).

 If this is called via kOfxImageEffectPluginPropOverlayInteractV2, drawing MUST use DrawSuite.
 
 If this is called via kOfxImageEffectPluginPropOverlayInteractV1, drawing SHOULD use OpenGL. Some existing plugins may use DrawSuite via kOfxImageEffectPluginPropOverlayInteractV1 if it's supported by the host, but this is discouraged.  

 Note that the interact may (in the case of custom parameter GUIS) or may
 not (in the case of image effect overlays) be required to swap buffers,
 that is up to the kind of interact.

 @param  handle handle to an interact instance, cast to an \ref OfxInteractHandle
 @param  inArgs has the following properties on an image effect plugin
     - \ref kOfxPropEffectInstance a handle to the effect for which the interact has been,
     - \ref kOfxInteractPropPixelScale the scale factor to convert canonical pixels to screen pixels
     - \ref kOfxInteractPropBackgroundColour the background colour of the application behind the current view
     - \ref kOfxPropTime the effect time at which changed occurred
     - \ref kOfxImageEffectPropRenderScale the render scale applied to any image fetched
     - \ref kOfxInteractPropKeyModifiers the state of the keyboard modifiers, if the host passes it (version 1.6, see \ref kOfxInteractHostPropSupportsKeyModifiers)

 @param  outArgs is redundant and is set to NULL

\pre
     - \ref kOfxActionCreateInstance has been called on the instance handle
     - the openGL context for this interact has been set
     -  the projection matrix will correspond to the interact's canonical view

 @returns
     - \ref kOfxStatOK the action was trapped and all was well
     - \ref kOfxStatReplyDefault the action was ignored
     - \ref kOfxStatErrFatal
     - \ref kOfxStatFailed something went wrong, the host should ignore this interact in future
 
    @actiondef
    inArgs:
      - OfxPropEffectInstance
      - OfxInteractPropDrawContext
      - OfxInteractPropPixelScale
      - OfxInteractPropBackgroundColour
      - OfxPropTime
      - OfxImageEffectPropRenderScale
      - OfxInteractPropKeyModifiers | host_optional=true
    outArgs:
*/
#define kOfxInteractActionDraw "OfxInteractActionDraw"

/** @brief

 This action is issued whenever the pen moves an the interact's has
 focus. It should be issued whether the pen is currently up or down.
 No openGL calls should be issued by the plug-in during this action.


 @param  handle handle to an interact instance, cast to an \ref OfxInteractHandle
 @param  inArgs has the following properties on an image effect plugin
     - \ref kOfxPropEffectInstance a handle to the effect for which the interact has been,
     - \ref kOfxInteractPropPixelScale the scale factor to convert canonical pixels to screen pixels
     - \ref kOfxInteractPropBackgroundColour the background colour of the application behind the current view
     - \ref kOfxPropTime the effect time at which changed occurred
     - \ref kOfxImageEffectPropRenderScale the render scale applied to any image fetched
     - \ref kOfxInteractPropPenPosition position of the pen in,
     - \ref kOfxInteractPropPenViewportPosition position of the pen in,
     - \ref kOfxInteractPropPenPressure the pressure of the pen,
     - \ref kOfxInteractPropKeyModifiers the state of the keyboard modifiers, if the host passes it (version 1.6, see \ref kOfxInteractHostPropSupportsKeyModifiers)

 @param  outArgs is redundant and is set to NULL

\pre
     - \ref  kOfxActionCreateInstance
     has been called on the instance handle
     - the current instance handle has had
     \ref kOfxInteractActionGainFocus called on it

\post
     -  if the instance returns \ref kOfxStatOK the host should not
     pass the pen motion to any other interactive object it may own that
     shares the same view.

 @returns
     -  \ref kOfxStatOK the action was trapped and the host should not pass the event to other objects it may own
     -  \ref kOfxStatReplyDefault the action was not trapped and the host can deal with it if it wants
 
    @actiondef
    inArgs:
      - OfxPropEffectInstance
      - OfxInteractPropPixelScale
      - OfxInteractPropBackgroundColour
      - OfxPropTime
      - OfxImageEffectPropRenderScale
      - OfxInteractPropPenPosition
      - OfxInteractPropPenViewportPosition
      - OfxInteractPropPenPressure
      - OfxInteractPropKeyModifiers | host_optional=true
    outArgs:
*/
#define kOfxInteractActionPenMotion "OfxInteractActionPenMotion"

/**@brief

 This action is issued when a pen transitions for the 'up' to the 'down'
 state.
 No openGL calls should be issued by the plug-in during this action.


 @param  handle handle to an interact instance, cast to an \ref OfxInteractHandle
 @param  inArgs has the following properties on an image effect plugin,
     - \ref kOfxPropEffectInstance a handle to the effect for which the interact has been,
     - \ref kOfxInteractPropPixelScale the scale factor to convert canonical pixels to screen pixels
     - \ref kOfxInteractPropBackgroundColour the background colour of the application behind the current view
     - \ref kOfxPropTime the effect time at which changed occurred
     - \ref kOfxImageEffectPropRenderScale the render scale applied to any image fetched
     - \ref kOfxInteractPropPenPosition position of the pen in
     - \ref kOfxInteractPropPenViewportPosition position of the pen in
     - \ref kOfxInteractPropPenPressure the pressure of the pen
     - \ref kOfxInteractPropKeyModifiers the state of the keyboard modifiers, if the host passes it (version 1.6, see \ref kOfxInteractHostPropSupportsKeyModifiers)

 @param  outArgs is redundant and is set to NULL

 \pre
     -  \ref kOfxActionCreateInstance
     has been called on the instance handle,
     -  the current instance handle has had
     \ref kOfxInteractActionGainFocus
     called on it

\post
     -  if the instance returns \ref kOfxStatOK, the host should not
     pass the pen motion to any other interactive object it may own that
     shares the same view.

 @returns
     -  \ref kOfxStatOK, the action was trapped and the host should not pass the event to other objects it may own
     -  \ref kOfxStatReplyDefault , the action was not trapped and the host can deal with it if it wants
 
    @actiondef
    inArgs:
      - OfxPropEffectInstance
      - OfxInteractPropPixelScale
      - OfxInteractPropBackgroundColour
      - OfxPropTime
      - OfxImageEffectPropRenderScale
      - OfxInteractPropPenPosition
      - OfxInteractPropPenViewportPosition
      - OfxInteractPropPenPressure
      - OfxInteractPropKeyModifiers | host_optional=true
    outArgs:
*/
#define kOfxInteractActionPenDown   "OfxInteractActionPenDown"

/**@brief

 This action is issued when a pen transitions for the 'down' to the 'up'
 state.
 No openGL calls should be issued by the plug-in during this action.

 @param  handle handle to an interact instance, cast to an \ref OfxInteractHandle
 @param  inArgs has the following properties on an image effect plugin,
 - \ref kOfxPropEffectInstance a handle to the effect for which the interact has been,
 - \ref kOfxInteractPropPixelScale the scale factor to convert canonical pixels to screen pixels
 - \ref kOfxInteractPropBackgroundColour the background colour of the application behind the current view
 - \ref kOfxPropTime the effect time at which changed occurred
 - \ref kOfxImageEffectPropRenderScale the render scale applied to any image fetched
 - \ref kOfxInteractPropPenPosition position of the pen in
 - \ref kOfxInteractPropPenViewportPosition position of the pen in
 - \ref kOfxInteractPropPenPressure the pressure of the pen
 - \ref kOfxInteractPropKeyModifiers the state of the keyboard modifiers, if the host passes it (version 1.6, see \ref kOfxInteractHostPropSupportsKeyModifiers)

 @param  outArgs is redundant and is set to NULL

 \pre
     -  \ref kOfxActionCreateInstance
     has been called on the instance handle,
     -  the current instance handle has had
     \ref kOfxInteractActionGainFocus called on it

 \post
     -  if the instance returns \ref kOfxStatOK, the host should not
     pass the pen motion to any other interactive object it may own that
     shares the same view.

 @returns
     -  \ref kOfxStatOK, the action was trapped and the host should not pass the event to other objects it may own
     -  \ref kOfxStatReplyDefault , the action was not trapped and the host can deal with it if it wants
 
    @actiondef
    inArgs:
      - OfxPropEffectInstance
      - OfxInteractPropPixelScale
      - OfxInteractPropBackgroundColour
      - OfxPropTime
      - OfxImageEffectPropRenderScale
      - OfxInteractPropPenPosition
      - OfxInteractPropPenViewportPosition
      - OfxInteractPropPenPressure
      - OfxInteractPropKeyModifiers | host_optional=true
    outArgs:
*/
#define kOfxInteractActionPenUp     "OfxInteractActionPenUp"

/**@brief

 This action is issued when a key on the keyboard is depressed.
 No openGL calls should be issued by the plug-in during this action.

 @param handle handle to an interact instance, cast to an \ref OfxInteractHandle
 @param inArgs has the following properties on an image effect plugin
     -  \ref kOfxPropEffectInstance a handle to the effect for which the interact has been,
     - \ref kOfxPropKeySym single integer value representing the key that was manipulated,
     this may not have a UTF8 representation (eg: a return key)
     -  \ref kOfxPropKeyString UTF8 string representing a character key that was pressed, some
     keys have no UTF8 encoding, in which case this is ""
     -  \ref kOfxPropTime the effect time at which changed occurred
     - \ref kOfxImageEffectPropRenderScale the render scale applied to any image fetched
     - \ref kOfxInteractPropKeyModifiers the state of the keyboard modifiers, if the host passes it (version 1.6, see \ref kOfxInteractHostPropSupportsKeyModifiers)

 @param  outArgs is redundant and is set to NULL

\pre
     - \ref kOfxActionCreateInstance
     has been called on the instance handle,
     -  the current instance handle has had
     \ref kOfxInteractActionGainFocus called on it

 \post
     -  if the instance returns \ref kOfxStatOK, the host should not
     pass the pen motion to any other interactive object it may own that
     shares the same focus.

 @returns
     - \ref kOfxStatOK , the action was trapped and the host should not pass the event to other objects it may own
     - \ref kOfxStatReplyDefault , the action was not trapped and the host can deal with it if it wants
 
    @actiondef
    inArgs:
      - OfxPropEffectInstance
      - kOfxPropKeySym
      - kOfxPropKeyString
      - OfxPropTime
      - OfxImageEffectPropRenderScale
      - OfxInteractPropKeyModifiers | host_optional=true
    outArgs:
*/
#define kOfxInteractActionKeyDown   "OfxInteractActionKeyDown"

/**@brief
 This action is issued when a key on the keyboard is released.
 No openGL calls should be issued by the plug-in during this action.

 @param handle handle to an interact instance, cast to an \ref OfxInteractHandle
 @param inArgs has the following properties on an image effect plugin
     -  \ref kOfxPropEffectInstance a handle to the effect for which the interact has been,
     - \ref kOfxPropKeySym single integer value representing the key that was manipulated,
     this may not have a UTF8 representation (eg: a return key)
     -  \ref kOfxPropKeyString UTF8 string representing a character key that was pressed, some
     keys have no UTF8 encoding, in which case this is ""
     -  \ref kOfxPropTime the effect time at which changed occurred
     - \ref kOfxImageEffectPropRenderScale the render scale applied to any image fetched
     - \ref kOfxInteractPropKeyModifiers the state of the keyboard modifiers, if the host passes it (version 1.6, see \ref kOfxInteractHostPropSupportsKeyModifiers)

 @param  outArgs is redundant and is set to NULL

 \pre
     - \ref kOfxActionCreateInstance
     has been called on the instance handle,
     -  the current instance handle has had
     \ref kOfxInteractActionGainFocus called on it

 \post
     -  if the instance returns \ref kOfxStatOK, the host should not
     pass the pen motion to any other interactive object it may own that
     shares the same focus.

 @returns
     - \ref kOfxStatOK , the action was trapped and the host should not pass the event to other objects it may own
     - \ref kOfxStatReplyDefault , the action was not trapped and the host can deal with it if it wants
 
    @actiondef
    inArgs:
      - OfxPropEffectInstance
      - kOfxPropKeySym
      - kOfxPropKeyString
      - OfxPropTime
      - OfxImageEffectPropRenderScale
      - OfxInteractPropKeyModifiers | host_optional=true
    outArgs:
*/
#define kOfxInteractActionKeyUp     "OfxInteractActionKeyUp"

/**@brief
 This action is issued when a key on the keyboard is repeated.
 No openGL calls should be issued by the plug-in during this action.

 @param handle handle to an interact instance, cast to an \ref OfxInteractHandle
 @param inArgs has the following properties on an image effect plugin
     -  \ref kOfxPropEffectInstance a handle to the effect for which the interact has been,
     - \ref kOfxPropKeySym single integer value representing the key that was manipulated,
     this may not have a UTF8 representation (eg: a return key)
     -  \ref kOfxPropKeyString UTF8 string representing a character key that was pressed, some
     keys have no UTF8 encoding, in which case this is ""
     -  \ref kOfxPropTime the effect time at which changed occurred
     - \ref kOfxImageEffectPropRenderScale the render scale applied to any image fetched
     - \ref kOfxInteractPropKeyModifiers the state of the keyboard modifiers, if the host passes it (version 1.6, see \ref kOfxInteractHostPropSupportsKeyModifiers)

 @param  outArgs is redundant and is set to NULL

 \pre
     - \ref kOfxActionCreateInstance
     has been called on the instance handle,
     -  the current instance handle has had
     \ref kOfxInteractActionGainFocus called on it

 \post
     -  if the instance returns \ref kOfxStatOK, the host should not
     pass the pen motion to any other interactive object it may own that
     shares the same focus.

 @returns
     - \ref kOfxStatOK , the action was trapped and the host should not pass the event to other objects it may own
     - \ref kOfxStatReplyDefault , the action was not trapped and the host can deal with it if it wants
 
    @actiondef
    inArgs:
      - OfxPropEffectInstance
      - kOfxPropKeySym
      - kOfxPropKeyString
      - OfxPropTime
      - OfxImageEffectPropRenderScale
      - OfxInteractPropKeyModifiers | host_optional=true
    outArgs:
*/
#define kOfxInteractActionKeyRepeat     "OfxInteractActionKeyRepeat"

/**@brief
 This action is issued when an interact gains input focus.
 No openGL calls should be issued by the plug-in during this action.

 @param handle handle to an interact instance, cast to an \ref OfxInteractHandle
 @param inArgs has the following properties on an image effect plugin
     - \ref kOfxPropEffectInstance a handle to the effect for which the interact is being used on,
     - \ref kOfxInteractPropPixelScale the scale factor to convert canonical pixels to screen pixels,
     - \ref kOfxInteractPropBackgroundColour the background colour of the application behind the current view
     - \ref kOfxPropTime the effect time at which changed occurred
     - \ref kOfxImageEffectPropRenderScale the render scale applied to any image fetched
     - \ref kOfxInteractPropKeyModifiers the state of the keyboard modifiers, if the host passes it (version 1.6, see \ref kOfxInteractHostPropSupportsKeyModifiers)

 @param  outArgs is redundant and is set to NULL

 \pre
     - \ref kOfxActionCreateInstance
 has been called on the instance handle,


 @returns
     - \ref kOfxStatOK  the action was trapped
     - \ref kOfxStatReplyDefault  the action was not trapped
 
    @actiondef
    inArgs:
      - OfxPropEffectInstance
      - OfxInteractPropPixelScale
      - OfxInteractPropBackgroundColour
      - OfxPropTime
      - OfxImageEffectPropRenderScale
      - OfxInteractPropKeyModifiers | host_optional=true
    outArgs:
*/
#define kOfxInteractActionGainFocus "OfxInteractActionGainFocus"

/**@brief
 This action is issued when an interact loses input focus.
 No openGL calls should be issued by the plug-in during this action.

 @param handle handle to an interact instance, cast to an \ref OfxInteractHandle
 @param inArgs has the following properties on an image effect plugin
     - \ref kOfxPropEffectInstance a handle to the effect for which the interact is being used on,
     - \ref kOfxInteractPropPixelScale the scale factor to convert canonical pixels to screen pixels,
     - \ref kOfxInteractPropBackgroundColour the background colour of the application behind the current view
     - \ref kOfxPropTime the effect time at which changed occurred
     - \ref kOfxImageEffectPropRenderScale the render scale applied to any image fetched
     - \ref kOfxInteractPropKeyModifiers the state of the keyboard modifiers, if the host passes it (version 1.6, see \ref kOfxInteractHostPropSupportsKeyModifiers)

 @param  outArgs is redundant and is set to NULL

 \pre
     - \ref kOfxActionCreateInstance
     has been called on the instance handle,


 @returns
     - \ref kOfxStatOK  the action was trapped
     - \ref kOfxStatReplyDefault  the action was not trapped
 
    @actiondef
    inArgs:
      - OfxPropEffectInstance
      - OfxInteractPropPixelScale
      - OfxInteractPropBackgroundColour
      - OfxPropTime
      - OfxImageEffectPropRenderScale
      - OfxInteractPropKeyModifiers | host_optional=true
    outArgs:
*/
#define kOfxInteractActionLoseFocus "OfxInteractActionLoseFocus"

/*@}*/
/*@}*/

/** @brief OFX suite that allows an effect to interact with an openGL window so as to provide custom interfaces.

*/
typedef struct OfxInteractSuiteV1 {	
  /** @brief Requests an openGL buffer swap on the interact instance */
  OfxStatus (*interactSwapBuffers)(OfxInteractHandle interactInstance);

  /** @brief Requests a redraw of the interact instance */
  OfxStatus (*interactRedraw)(OfxInteractHandle interactInstance);

  /** @brief Gets the property set handle for this interact handle */
  OfxStatus (*interactGetPropertySet)(OfxInteractHandle interactInstance,
				      OfxPropertySetHandle *property);
} OfxInteractSuiteV1;

#ifdef __cplusplus
}
#endif


/** @propset InteractDescriptor
    write: host
    props:
      - OfxInteractPropHasAlpha
      - OfxInteractPropBitDepth
*/

/** @propset InteractInstance
    write: host
    props:
      - OfxPropEffectInstance
      - OfxPropInstanceData | write=all
      - OfxInteractPropPixelScale
      - OfxInteractPropBackgroundColour
      - OfxInteractPropHasAlpha
      - OfxInteractPropBitDepth
      - OfxInteractPropSlaveToParam | write=plugin
      - OfxInteractPropSuggestedColour
*/

#endif
