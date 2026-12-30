<!-- SPDX-License-Identifier: CC-BY-4.0 -->
<!-- Copyright OpenFX and contributors to the OpenFX project. -->
# ofxtesthost design notes

How the test host is put together, and the reasons for its main design
decisions. See `README.md` for how to use it.

## Goals

- A host in modern C++, written directly against the OFX C API rather than on
  top of `HostSupport`.
- Use the host side of `openfx-cpp`, including its type-safe accessors for
  every property the host reads or writes, so that the host also tests those
  bindings.
- Exercise a plugin end to end: load, describe, describe-in-context, create
  an instance, set parameters, negotiate clip preferences, render a frame,
  read the result back, and chain several plugins.
- Be a test tool: check pixel values, log what the plugin did wrong, and give
  a useful report if the plugin crashes.

Non-goals, at least for now: fields, GPU render other than Metal and CUDA,
OpenGL (V1) overlay interacts, custom parameter interacts, custom parameter
interpolation, and converting pixels between colourspaces.

## Layout

The parts that work the same way in every host come from openfx-cpp's host
building blocks, under `openfx-cpp/include/openfx/host/`
(`namespace openfx::host`). These are header-only, and each one can be used
without the others. They are `PropertySet` (the metadata-driven property store
and `OfxPropertySuiteV1`), `PluginBinary` (loading a plugin binary or bundle
and enumerating its plugins, plus the standard plugin search paths), the
default memory, multithread, message, progress and timeline suites, `Host`
(the `OfxHost` struct, its property set and the suite container behind
`fetchSuite`), `Plugin` (main-entry calls, load/unload, describe), and the
effect model itself (`Param`, `ParamSet`, `Clip`, `Image`, `EffectDescriptor`,
`EffectInstance`, the image effect and parameter suites, and the action
sequences that the specification defines). The overlay interact model is there
too: `InteractDescriptor`, `InteractInstance` and the interact suite, with the
abstract `DrawContext`, which a host implements to back the OFX 1.5 draw
suite. The pixel depth and component vocabulary is common code in
`openfx/ofxPixels.h`.

This directory has the parts that are specific to this host, and the test
tooling:

| File | Responsibility |
|---|---|
| `Host.{h,cpp}` | The test host's identity and capabilities, and the suites it registers. |
| `Effect.{h,cpp}` | `ImageBuffer` (pixel storage with guard bytes), `TestImage` and `TestClip`, `Project`, and `EffectInstance`: the derived class that supplies the buffers, the depth and component policy, the render window, the colour management negotiation, identity copying and the post-render checks. Plus parameter parsing and the descriptor pretty-printer. |
| `Interact.{h,cpp}` | `Overlay`: the effect's interact while the host drives it, including the view the interact is drawn in, the scripted events from the command line, and (through `DrawRecorder.h`) the recorded draw commands and their rasterisation. |
| `DrawRecorder.h` | `RecordingDrawContext`, this host's `DrawContext`, which appends every draw-suite call to a `DrawCommand` list instead of drawing; also `rasterise()` and the neutral palette. |
| `ImageIO.{h,cpp}` | PPM/PFM read and write, solid and ramp test images. |
| `main.cpp` | Command line, the driver loop, the randomiser, the crash handler. |

`openfx::host::EffectInstance` is abstract. It sends the actions and owns the
property sets, and calls virtual functions for everything that depends on the
host:

- `makeClip()` creates each clip. This host returns a `TestClip`, which stores
  the pixel buffer and the list of image handles that the plugin currently has.
- `clipProperties()` returns a clip's negotiated format. This host chooses it in
  `pickDepth` and `pickComponents`.
- The suites call `fetchImage`, `releaseImage`, `clipRegionOfDefinition` and
  `abort`.
- `beforeAction()` and `afterAction()` are called around every action, with its
  argument sets. A host can use them to add its own properties or to read
  properties that the base class ignores. This host doesn't need them.

Virtual functions of a derived class can't be called from the base class's
constructor or destructor. So the derived constructor calls `createClips()` after
its own members have been constructed, and the derived destructor calls
`destroyInstance()` while the plugin can still call the host.

`HostSupport`'s `ofxhImageEffect.h` separates generic code from host-specific
virtual functions in a similar way. In openfx-cpp, though, each OFX handle points
directly to an object and each suite is a plain C struct, so a host can replace
one part, or call C directly, and still use the rest.

## Property sets from metadata

`openfx-cpp/include/openfx/ofxPropsBySet.h` is generated from the `@propset` and
`@actiondef` blocks in the headers. It lists the properties in every property set
and in every action's inArgs and outArgs, each with its `PropDef` (type,
dimension, enum values and default).

`openfx::host::PropertySet(setName)` looks up a set and defines all of its
properties with the right type and dimension.
`PropertySet::forAction(action, "inArgs")` does the same for an action's
arguments. There are two exceptions. An optional property without a default is
left out until host code or the plugin writes it. A property with more than one
type, such as `OfxParamPropDefault`, is created when it is first written, with
the type of that value.

This has several effects:

- A plugin that reads a property the spec says the host must provide always
  finds it defined, with a zero/empty value at worst. A plugin that reads an
  optional property the host has not set gets `kOfxStatErrUnknown`, so it can
  tell that the host left the property out.
- A plugin may write a property that isn't in the set if the metadata has a
  definition for it. The property is created with the type from the metadata. If
  the metadata doesn't have the property either, the write fails with
  `kOfxStatErrUnknown`, as the specification requires, and the host logs a
  warning. This catches misspelt property names. (TestProps deliberately sets a
  host-specific property from `examples/host-specific-props`, which causes this
  warning.)
- Host code can create any property. If the host expects a plugin to write one of
  the host's own properties, or a property whose name includes a clip name, it
  must `define()` the property first. `set()` also creates a property that isn't
  defined, and logs it under `--verbose`.
- Writes with the wrong type or an out-of-range index fail with the status
  codes in the specification, and are logged. Ints and doubles are converted
  to each other, as other hosts do.
- Host-written values are set through the generated `openfx::host::propsets`
  accessor classes (`ImageEffectHost`, `EffectInstance`, `ClipInstance`,
  `Image`, `ImageEffectActionRender_InArgs`, ...), so the compiler catches a
  wrong property name or type.

An instance's property set has the descriptor's set as its parent. If the
instance doesn't have a property, it is read from the descriptor. Properties that
are in both sets start with the descriptor's values. This is the inheritance rule
described in issue #177, and it applies to every property.

Default values come from the metadata: a `@propdef` can have a `default:`, which
`PropertySet` uses when it defines the property. The host sets only the defaults
that aren't constants: the labels and script name, which come from the
parameter's name, and the minimum, maximum, display range, default and animation
flag, which depend on the parameter's type.

## Handles

An OFX handle is a pointer to one of the host's objects, cast to the opaque
handle type: `PropertySet*` for `OfxPropertySetHandle`, `EffectBase*` (a
descriptor or instance) for `OfxImageEffectHandle`, `InteractBase*` (likewise)
for `OfxInteractHandle`, `DrawContext*` for `OfxDrawContextHandle`, `Clip*`,
`Param*`, `ParamSet*`, and a `MemoryBlock*` for image memory.

`Image` derives from `PropertySet`, and an image's handle is its property set, so
`clipReleaseImage` can get the `Image` with a static downcast. `OfxHost::fetchSuite`
receives only the host's property set, so that set has a pointer back to its
`Host`. The suite lookup therefore doesn't need any globals.

## Rendering

For each frame the host calls GetRegionOfDefinition, GetRegionsOfInterest,
GetFramesNeeded, IsIdentity, BeginSequenceRender, Render, EndSequenceRender and
PurgeCaches. Many plugins depend on the host to do two things:

- The render window is the region of definition clipped to the project extent.
  This matters for a generator, which may declare an infinite region.
- A spatial parameter whose default is declared in normalised coordinates is
  scaled by the project size when the instance is created. The Rectangle
  example, for instance, relies on this.

The pixel depth is the first of float, byte and short that the plugin
supports. Each clip's components are the first type listed for that clip,
unless `--components` gives a type that the clip supports. The specification
lets a host pick any supported type, and hosts differ, so you can use
`--components` to reproduce another host's choice. For example, a plugin that
lists alpha first for its masks but only handles RGBA works on a host that
prefers RGBA, and fails here by default. Input buffers are converted lazily to
the clip's negotiated format when the plugin fetches them, so a chain of
plugins with different depths works. If IsIdentity returns a clip, the host
copies that clip's image and skips Render. The plugin may also return another
time, but the host holds only the frame being rendered, so it copies that
frame and logs this under `--verbose`.

The status a plugin returns means one of three things. kOfxStatOK means the
plugin has given its own reply, kOfxStatReplyDefault means "do what the
specification says", and anything else is an error. The functions in
`openfx::host::EffectInstance` that send actions distinguish these cases (see
the comment above them). The host stops on an error from Load, the describes,
CreateInstance, the edit brackets and parameter changes, the queries before a
render, IsIdentity and PurgeCaches, just as it does on an error from Render:
it prints `ERROR:` and exits with status 2. An error from SyncPrivateData,
which is sent as the instance is destroyed, can only be reported. If the
overlay's Describe fails, the host leaves the overlay out with a warning,
since the effect works without it.

The host gets the clip preferences in two steps: `queryClipPreferences()` returns
the plugin's reply, and `applyClipPreferences()` applies it to the clips. The host
can look at the reply in between. This host declares that it doesn't support
multiple clip depths, and in that case the specification says that a plugin
should leave every clip at the same depth. A plugin may ask for different depths
anyway, as the DepthConverter example does. The host warns about this, but still
gives the plugin what it asked for, since images are converted when they are
fetched.

Each time it asks for clip preferences, the host offers its own choices, not the
results of an earlier reply. If the plugin returns the default, the clips go back
to those choices, since the specification says that the host should then "use the
default values". Only the output and the connected inputs have per-clip
properties for the plugin to set, as the specification lists them. If a plugin
sets one of these properties for an input without checking that the input is
connected, the call fails here, as it would on any strict host.

`--param` values are applied with BeginInstanceChanged / InstanceChanged /
EndInstanceChanged around each change, as the specification requires. Plugins
that cache state depend on this. A keyframe (`--param NAME@TIME=VALUE`) sends
the same three actions, at the key's time. All of the parameters are set
between one BeginInstanceEdit and one EndInstanceEdit, as if a user had opened
the effect's controls and edited them. SyncPrivateData is sent once more just
before the instance is destroyed.

## What the plugin says it needs

A host can use three actions to ask a plugin what it needs before the plugin
fetches any images. `openfx::host::EffectInstance` has a function for each one. It
creates the per-clip out-args that the specification defines
(`OfxImageClipPropRoI_<clip>`, `OfxImageClipPropFrameRange_<clip>`) and sets each
one to its default before the action, so a plugin doesn't have to set all of
them:

- GetRegionsOfInterest, for the render window: the region of each input the
  plugin needs. Clips that the plugin says nothing about keep the requested
  region.
- GetFramesNeeded, for the frame: a 2N-dimensional list of frame ranges per
  input, defaulting to the single frame. An odd dimension is a plugin bug and
  is reported.
- GetTimeDomain, once per instance, for a general effect alone, as the
  specification requires. In any other context, or when the plugin returns
  no range, the host's own frame range stands.

The host then checks the plugin against the first two. `fetchImage` warns if
the plugin fetches a clip at a time outside the ranges it declared, or a clip
for which it declared an empty region of interest. Another host might have no
image to return in these cases.

The specification requires a host to call GetFramesNeeded only if the plugin sets
`kOfxImageEffectPropTemporalClipAccess`. This host always calls it, to find
plugins that need other frames but haven't declared temporal access.

## Colour management

OFX 1.5 (`ofxColour.h`) has five styles ordered None < Basic < Core < Full <
OCIO, and `--colour-management none|basic|core` chooses which of them the host
advertises. Full needs a real colour pipeline and OCIO needs the OCIO library,
so neither is offered.

The specification says which side sets each property:

| Property | Set on | By |
|---|---|---|
| `kOfxImageEffectPropColourManagementStyle` | the host's property set | the host, always |
| `kOfxImageEffectPropColourManagementAvailableConfigs` | the host's property set | the host, when the style is not None |
| `kOfxImageEffectPropColourManagementStyle` | the effect descriptor | the plugin, in Describe |
| `kOfxImageEffectPropColourManagementStyle` | the effect instance | the host: the negotiated style, always, even when it is None |
| `kOfxImageEffectPropColourManagementConfig` | the effect instance | the host |
| `kOfxImageEffectPropDisplayColourspace` | the effect instance | the host, for a native style |
| `kOfxImageClipPropColourspace` | each input clip instance | the host |
| `kOfxImageClipPropPreferredColourspaces` | each input clip instance | the plugin, through the GetClipPreferences out-args |
| `kOfxImageClipPropPreferredColourspaces` | the output clip instance | the host |
| `kOfxImageClipPropColourspace` | the output clip instance | the host, from the GetOutputColourspace result |

The style is negotiated as the specification describes ("the highest style
supported by both host and plug-in should usually be chosen by the host"), so
the instance gets `min(plugin, host)`. A plugin that asks for Full or OCIO
here gets Core or Basic. That is safe because each style's colourspaces are a
subset of the next style's, and the host logs the downgrade at Debug. A plugin
that declares nothing wants no colour management and gets None. The
ColourSpace examples compute the same minimum themselves in DescribeInContext,
from the host's advertised style, and get the same result.

The style, the config, the display colourspace and the input clips'
colourspaces are all written before CreateInstance, because a plugin reads
them from its first action onwards (the ColourSpace examples, for instance,
read the style in GetClipPreferences). Colour management does not apply to a
mask clip or to a clip that carries alpha alone, and
`kOfxImageClipPropColourspace` stays unset on those clips, as the
specification requires.

The host asks for the output colourspace right after the clip preferences,
because they include the plugin's colourspace preferences, and because the
specification requires the action to be sent again whenever anything
colour-related changes. The host offers its working colourspace followed by the
generic `ofx_scene_linear`, which the specification recommends as a fallback. If
the plugin returns a reference to a clip (`OfxColourspace_<clip>`), the host sets
the output clip to that clip's colourspace, since that is what a plugin expects
to read back.

The host warns if the negotiated style doesn't include the plugin's choice. It
doesn't warn if the choice just isn't in the host's list, because the
specification allows a plugin to ignore the list. A motion-vector plugin, for
example, should return `ofx_raw` whatever the host prefers.

`openfx/ofxColourspaces.h` has the style enum and the config's colourspaces and
roles. `IsBasic`, `IsCore` and the encoding come from the macros in the config
header, so they always match the config.

`basicColourspaceFor` uses the encoding to find the basic colourspace that is
equivalent to another colourspace. By definition, that is the one with the same
encoding and reference space. The host needs it when `--colourspace` gives a
colourspace of the style the host advertises, but the plugin supports only a
lower style. For example, with `--colour-management core --colourspace ACEScct`
the host gives a Basic plugin `ofx_scene_log`. With `srgb_display` it gives
`ofx_display_sdr`.

This host doesn't convert pixels between colourspaces; it tests only the
negotiation. If a plugin asks for an input in a colourspace that the host isn't
working in, the host keeps its own colourspace and logs this at Debug. The
specification allows this: "In the event that the host cannot supply images in a
requested colourspace, it may supply images in any valid colourspace. Plug-ins
must check `kOfxImageClipPropColourspace`".

## Tiles and render scale

`renderFrame(time)` renders one frame. `tilesOf()` splits the render window (into
a number of tiles with `--tiles N`, or into tiles of a fixed size with
`--tile WxH`), and `renderTiles()` sends one Render action per tile, all between
the one BeginSequenceRender and EndSequenceRender that the specification requires.
`--tiles N` splits the window as evenly as it can, at `i * extent / N`.
`--tile WxH` uses as many whole tiles as fit, with a smaller tile at the top and
right. Tiles of unequal size are the most likely to show a bug, so the tests use
them. The window is never padded to a multiple of the tile size.

The host allocates one `ImageBuffer` for the whole frame, and each tile is a view
of it. The plugin gets an image whose bounds are the tile, whose row bytes are
the frame's, and whose data pointer is `pixelData(tile.x1, tile.y1)`.
`kOfxImagePropRegionOfDefinition` still describes the whole frame. No pixels are
copied, and the guard bytes around the frame buffer still protect every tile.

Input images work the same way, using the region that the plugin passes to
`clipGetImage`. Their bounds are that region, converted from canonical to pixel
coordinates and clipped to the clip's image, and their region of definition is
the whole input.

If a plugin reads or writes outside a tile but inside the frame, it doesn't
corrupt memory; it just gives the wrong pixels. `--check-tiles` finds this. It
renders the frame a second time without tiles, reports the first pixel where the
two renders differ, and fails the run. The output is always the tiled render.

At a render scale other than 1, canonical and pixel coordinates differ. The
project, the region of definition and spatial parameters are canonical, while
the render window and every image bound are in pixels. `canonicalToPixel()` is
the specification's mapping, `X' = X * SX / PAR` and `Y' = Y * SY`, rounded
outwards. Inputs are resampled by nearest neighbour (`ImageBuffer::resampled`)
into a second buffer on the clip, so the original is still available for the
next render, and the guard bytes surround the buffer that the plugin used.
Each buffer records the scale and pixel aspect ratio of its pixels, so the
host resamples only an input that isn't at the render scale already, such as
the source image. An output that the previous plugin in a chain rendered at
that scale passes through unchanged, and the host works out a clip's region of
definition from its buffer in canonical coordinates. Box filtering would give
better pixels, but would make an `--expect` at a scaled coordinate depend on
the filter rather than on the plugin.

Tiles and render scale both depend on the plugin's declarations of
`kOfxImageEffectPropSupportsTiles` and
`kOfxImageEffectPropSupportsMultiResolution` on the descriptor. A plugin that
declares neither is rendered whole and at scale 1, with an info message. The
host warns only if a plugin declares support and then fails.

## Overlay interacts

A host sends an overlay's actions to a separate entry point, not to the plugin's
main entry point. The plugin sets that entry point on its effect descriptor
(`kOfxImageEffectPluginPropOverlayInteractV2`, or V1 for an OpenGL overlay).

`openfx::host::InteractDescriptor` stores the entry point and the
"InteractDescriptor" property set. Each effect instance has an
`InteractInstance`, which stores the "InteractInstance" set, with the
descriptor's set as its parent. Both classes derive from `InteractBase`, and an
`OfxInteractHandle` is a pointer to an `InteractBase`, because a plugin calls
`interactGetPropertySet` on a descriptor during Describe and on an instance after
that.

The instance also stores the view (viewport size, pixel scale, background and
suggested colour). It writes the view to its property set and to every action's
in-args, since a host must supply those values. As the specification requires, an
overlay is described once per effect descriptor, created after the effect
instance, and destroyed before it.

An `OfxDrawContextHandle` points to an `openfx::host::DrawContext`
(`ofxDrawSuiteHost.h`). It checks every call against the specification, and calls
virtual functions to do the drawing. A draw context is open only during a Draw
action, so if a plugin keeps the handle and draws later, the call returns
`kOfxStatFailed`.

This host has no display, so its `testhost::RecordingDrawContext`
(`DrawRecorder.h`) adds a `DrawCommand` to a list for each call: colour, line
width, stipple, each primitive with its points, and each text with its position.
Each command includes the colour, line width and stipple at the time of the call.
`rasterise()` converts the recorded lines, rectangles, polygons and ellipses to
pixels, and `--draw-out` writes them to a file. Text is recorded but not drawn,
since the font is the host's choice.

`--interact` creates the overlay, and `--pen`, `--key`, `--focus` and `--draw`
script a session in command-line order. The session runs after the parameters
are set and before the frame is rendered, so a pen drag that moves a parameter
shows up in the render. Pen positions are canonical. The viewport position is
derived from the same projection that gives the pixel scale, and here that
projection maps the whole project onto the viewport, so `--viewport` is the
only option that makes the pixel scale anything other than 1. If `--param`
changes a parameter that the interact is slaved to
(`kOfxInteractPropSlaveToParam`), the host redraws the interact. It also does
so, after the script has run, if the plugin called `interactRedraw`.

The host supports only V2 overlays. A V1 overlay draws with OpenGL, and this host
has no OpenGL context. Several of the Support plugins have a V1 overlay. The host
reports this and doesn't create the overlay.

## Diagnostics

- `--verbose` logs every action with its status, every image fetch and
  release, suites the plugin asked for that the host lacks, and property
  anomalies.
- After Render the host reports any image handle the plugin did not release.
- If a plugin crashes, a signal handler prints the plugin, the current action and
  a backtrace, such as "SIGSEGV during Render in net.sf.openfx.noisePlugin",
  before the process exits.

## String lifetimes

Issue #273 is still deciding how long a string returned by the host stays valid,
so the host can apply any of the proposed rules. `openfx::host::Strings`
(`openfx/host/ofxStringLifetime.h`) keeps a stack of string stores for each
thread: one for each entry call in progress, and one for when there is none.

- `Plugin::call`, `InteractDescriptor::call`, setHost and the multithread suite's
  threads mark the start and end of each entry call.
- When a plugin changes a value, the strings that came from that value expire.
- Host code reads and writes properties through `PropertySet::hostSuite()`
  instead of `suite()`. The host may do this inside a plugin's suite call, and it
  must not cause the plugin's strings to expire.

Under a strict lifetime, each string is an `openfx::GuardedText`, a copy in its
own memory pages. When the string expires, the pages are made inaccessible, so a
late read faults immediately. AddressSanitizer would also catch the read, but only
in a sanitized build. The addresses of expired strings aren't reused for a while,
so if a plugin passes an expired string back to a set call, the host can detect it
without reading the string.

`ofxtest/StringAudit.h` checks a host in the same way from the plugin's side. It
wraps any C `OfxPlugin`, and replaces the suites that the plugin fetches with
suites that record and recheck every string the host returns. It also passes the
plugin's own strings to the host as guarded copies. It reads the host's memory
through a pipe, so it can report a string that the host has unmapped instead of
crashing.

## Build

CMake builds the host as `ofxtesthost` (`TestHost/CMakeLists.txt`), at C++20
for that target alone. Under C++20 the openfx-cpp headers use `std::span`;
otherwise they would need the tcb-span Conan package. It also builds
`ofxtesthost-tests`, the unit tests in `tests/` for the host's image files,
its draw recorder and its configuration file. That program links every host
source but `main.cpp`, and registers a CTest test `testhost.NAME` for each
`tests/test_NAME.cpp`. When the example plugins are built, CMake also
registers the `host.*` CTest tests, which run the host against the plugins
with `--expect` pixel checks. The build lays every plugin out as a bundle in
`plugins/` in the build tree, and each test gives the host a plugin as
`$<TARGET_FILE:...>`, which is the plugin's binary inside that bundle, so the
tests don't depend on the build path.

pcons builds the host in a C++20 clone of the C++17 environment, and with
`BUILD_PLUGINS=1` declares the same tests as `project.Test()` entries that
run the host against the freshly built bundles. The colour management tests
need the ColourSpace examples, which are built only when CImg and spdlog come
from Conan, so those tests are declared behind the same guard. Tests execute
in the build directory, so their bundle paths are build-relative, and the
host target depends on the bundles, so `pcons test` builds the bundles first.

Because the project's build directory (`build/pcons/<variant>`) differs from
the CLI's default, `pcons test` must be told where the manifest is:
`pcons -B build/pcons/release test`. The build script uses an explicit `-B` as
it is, and puts only the default build under `build/pcons/`.

## Fuzzing

The host itself chooses the random settings (`--randomize SEED`), because it needs
the plugin's descriptor: the parameter ranges, choice options, optional clips and
contexts are known only after DescribeInContext. It prints the equivalent
explicit command line, so you can repeat a run without the seed, even with a
different version of the host.

`fuzz.py` runs the host once per seed, in a separate process each time because a
plugin crash ends the process, and classifies the result from the host's output.
It first runs each plugin without random settings, so that a plugin that never
works in this host isn't reported as a new failure. It then shortens the command
line for each distinct failure by removing one option at a time, for as long as
the same failure occurs.

Two features of the host make the results useful. The crash handler reports the
plugin and the action. The guard bytes around every image buffer detect a
plugin's out-of-bounds write and give a warning after the render; without them,
the write could corrupt the heap and crash the host later.

## Animation

`openfx::host::Param` stores a `ParamValue` (doubles, ints or a string, depending
on the parameter's type) and, if it has keys, the keys in time order.

- `value(t)` is the static value if there are no keys. Otherwise it follows the
  parameter reference's "Animation" rule for the type. Numeric types interpolate
  linearly between the two keys around `t`, and integer types round the result.
  Other types use the value of the key before `t`. Before the first key and after
  the last, the value is that key's value.
- `derivative(t)` is the slope at `t`. It is zero outside the keys, and for the
  types that don't interpolate.
- `integral(t1, t2)` is exact. It splits the range at every key and adds the area
  of each piece.
- `setValueAtTime` adds or replaces a key.
- `setValue` sets the static value or, if the parameter has keys, the value at the
  current time, as the specification requires. The current time is the effect's
  `currentTime()`, which by default is the timeline suite's current time. A host
  with a timeline per viewer can override it; this host has a single timeline.

The parameter suite is a thin layer over `Param`. `kOfxParamPropIsAnimating` shows
whether the parameter has any keys.

The descriptor's `kOfxParamPropAnimates` determines which types animate. Its
default for each type comes from the same table that gives each type its kind
and arity. The numeric types animate; group, page and push button parameters
cannot; and string, custom, boolean, choice and string-choice parameters
animate only if the plugin asks, because this host does not declare support
for animating them. `setValueAtTime` on a parameter that does not animate sets
the value instead, with a note under `--verbose`, since the host would never
use the key.

With `--frames`, the host sends one BeginSequenceRender with the whole range and
the frame step, calls `renderFrame(t)` for each frame, and then sends one
EndSequenceRender. If `renderFrame` is called by itself, it sends the begin and
end actions for that frame. In a sequence, the render arguments contain the
range, the step and `kOfxImageEffectPropSequentialRenderStatus`. The host renders
the frames in order on one instance, so it supports
`kOfxImageEffectInstancePropSequentialRender`, and declares that it does.

The host reads `kOfxImageEffectFrameVarying` from the clip preferences and reports
it. A host with a cache could use it to decide whether to reuse a frame; this host
always renders every frame.

A chain renders each frame through every effect before moving to the next
frame, because effect N+1's input is effect N's output at that frame.

## Open questions

- Should the host require C++20, or should the tree depend on tcb-span so that
  the host can be built at C++17 like everything else?
- Should keyframes support tangents, and custom interpolation through
  `kOfxParamPropCustomInterpCallbackV1`? At present, interpolation is linear
  only.
- Should the host convert between colourspaces, so that it can supply the
  input colourspace that a plugin prefers?
