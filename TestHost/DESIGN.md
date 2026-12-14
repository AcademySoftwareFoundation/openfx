<!-- SPDX-License-Identifier: CC-BY-4.0 -->
<!-- Copyright OpenFX and contributors to the OpenFX project. -->
# ofxtesthost design notes

Reference notes on how the test host is put together, the decisions behind
it, and the problems it found while being built. `README.md` is the
user-facing description; this file explains the "why".

## Goals

- A host in modern C++ written directly against the OFX C API, not on
  `HostSupport`, which predates C++11 and carries a decade of accretion.
- Build on the host side of `openfx-cpp`, and use its type-safe property
  accessors for every property the host reads or writes, so the host is a
  real consumer of those bindings.
- Exercise a plugin end to end: load, describe, describe-in-context, create
  an instance, set parameters, negotiate clip preferences, render a frame,
  read the result back, and chain several plugins.
- Be a test tool: assert pixel values, log what the plugin did wrong, and
  survive plugin misbehaviour with a useful report.

Non-goals, at least for now: fields, GPU render other than Metal and CUDA,
OpenGL (V1) overlay interacts, custom parameter interacts, custom parameter
interpolation, and converting pixels between colourspaces.

## Layout

The parts that work the same way in every host come from openfx-cpp's host
building blocks, under `openfx-cpp/include/openfx/host/`
(`namespace openfx::host`). These are header-only, and each one can be used
without the others. They are `PropertySet` (the metadata-driven property
store and `OfxPropertySuiteV1`), `PluginBinary` (loading a plugin binary or
bundle and enumerating its plugins, plus the standard plugin search paths),
the default memory, multithread, message, progress and timeline suites,
`Host` (the `OfxHost` struct, its property set and the suite container behind
`fetchSuite`), `Plugin` (main-entry calls, load/unload, describe), and the
effect model itself (`Param`, `ParamSet`, `Clip`, `Image`, `EffectDescriptor`,
`EffectInstance`, the image effect and parameter suites, and the action
sequences that the specification fixes). The overlay interact model is there
too: `InteractDescriptor`, `InteractInstance` and the interact suite, with
the abstract `DrawContext`, which a host implements to back the OFX 1.5 draw
suite. The pixel depth and component vocabulary is common code in
`openfx/ofxPixels.h`.

This directory holds the parts that this host decides for itself, and the
test tooling:

| File | Responsibility |
|---|---|
| `Host.{h,cpp}` | The test host's identity and capabilities, and the suites it registers. |
| `Effect.{h,cpp}` | `ImageBuffer` (pixel storage with guard bytes), `TestImage` and `TestClip`, `Project`, and `EffectInstance`: the derived class that supplies the buffers, the depth and component policy, the render window, the colour management negotiation, identity copying and the post-render checks. Plus parameter parsing and the descriptor pretty-printer. |
| `Interact.{h,cpp}` | `Overlay`: the effect's interact while the host drives it, including the view the interact is drawn in, the scripted events from the command line, and (through `DrawRecorder.h`) the recorded draw commands and their rasterisation. |
| `DrawRecorder.h` | `RecordingDrawContext`, this host's `DrawContext`, which appends every draw-suite call to a `DrawCommand` list instead of drawing; also `rasterise()` and the neutral palette. |
| `ImageIO.{h,cpp}` | PPM/PFM read and write, solid and ramp test images. |
| `main.cpp` | Command line, the driver loop, the randomiser, the crash handler. |

`openfx::host::EffectInstance` is abstract. It drives the actions and owns
the property sets, and it calls back into the host for everything it cannot
know. Clips are created through a virtual `makeClip()`, so that `TestClip` can
carry the pixel buffer and the list of image handles the plugin currently
holds. The clips' negotiated format comes from a virtual `clipProperties()`,
which is where `pickDepth` and `pickComponents` live. Because both functions
are virtual, they are unavailable while the base constructor runs, so the
derived constructor calls `createClips()` once its own members exist.
Symmetrically, the derived destructor calls `destroyInstance()` while the
plugin can still reach the host. The suites call `fetchImage`,
`releaseImage`, `clipRegionOfDefinition` and `abort` the same way.
`HostSupport`'s `ofxhImageEffect.h` makes the same split between generic
mechanics and host-specific virtuals. The difference is that here every
object is the thing its OFX handle points to, and every suite is a plain C
struct, so a host can replace any one piece, or call C directly, without
giving up the rest. Every action goes out through `EffectInstance::action()`,
between two more virtuals, `beforeAction()` and `afterAction()`. These see the
argument sets that the drivers built, so a host can add a property of its
own, or read a property that a driver ignores, without rewriting the driver.
This host has nothing to add.

## Property sets from metadata

This is the central idea of the design.
`openfx-cpp/include/openfx/ofxPropsBySet.h` (generated from the `@propset`
and `@actiondef` blocks in the headers) lists every property of every
property set and every action's inArgs/outArgs, each with its `PropDef`
(type, dimension, enum values, default).
`openfx::host::PropertySet(setName)` looks up the set and pre-defines every
single-typed property with the correct storage type and dimension, except an
optional property that has no default, which stays unset until host code or
the plugin writes it. `PropertySet::forAction(action, "inArgs")` does the
same for an action's arguments. The store contains no host-specific policy,
so it belongs to openfx-cpp's host side, with the rest of the effect model,
rather than to this host. Multi-typed properties such as `OfxParamPropDefault` are created
on first write with the writer's type.

Consequences:

- A plugin that reads a property the spec says the host must provide always
  finds it defined, with a zero/empty value at worst. A plugin that reads an
  optional property the host has not set gets `kOfxStatErrUnknown`, so it can
  tell that the host left the property out.
- A plugin may write, through the suite, a property that the set does not
  list but the metadata knows; the property is created with the metadata's
  type. A name that the set does not define and the metadata does not know
  is refused with `kOfxStatErrUnknown`, as the specification says, and the
  host logs a warning, so a misspelt property becomes a finding rather than a
  value nobody reads. (TestProps deliberately sets a host-specific property
  from `examples/host-specific-props`, to see a host refuse it, and so
  triggers that warning.) Host code is not held to this rule. The host
  `define()`s first any property of its own that a plugin is expected to
  write, such as the per-clip out-args that the drivers name after each clip,
  and `set()` still creates an undeclared property, logging it under
  `--verbose`. Diagnostics like these are how the two wrong `@propdef`s
  (below) came to light.
- Writes with the wrong type or an out-of-range index are refused with the
  spec status codes and logged, which catches plugin and metadata mistakes
  alike. Int and double are coerced both ways, since real hosts do the same.
- Host-written values are set through the generated `openfx::host::propsets`
  accessor classes (`ImageEffectHost`, `EffectInstance`, `ClipInstance`,
  `Image`, `ImageEffectActionRender_InArgs`, ...), so a wrong property name
  or type in the host is a compile error.

An instance's property set has a parent: reads of properties absent locally
fall through to the descriptor, and properties present in both sets are
seeded from the descriptor at construction. This is the inheritance rule
documented in issue #177, applied uniformly rather than to a hand-picked list.

Spec defaults that plugins rely on come from the metadata: a `@propdef` may
carry a `default:`, and `PropertySet` seeds that default when it pre-defines
the property. The host sets by hand only what a constant cannot express: the
labels and script name derived from a parameter's name, and the min/max,
display range, default and animation flag that depend on the parameter's
value type.

## Handles

An OFX handle is a pointer to the host's own object, cast through the opaque
handle type: `PropertySet*` for `OfxPropertySetHandle`, `EffectBase*`
(descriptor or instance) for `OfxImageEffectHandle`, `InteractBase*`
(likewise) for `OfxInteractHandle`, `DrawContext*` for
`OfxDrawContextHandle`, `Clip*`, `Param*`, `ParamSet*`, and a `MemoryBlock*`
for image memory. `Image` derives from `PropertySet`, so the property-set
handle given to a plugin for an image *is* the image, and `clipReleaseImage`
recovers the image with a static downcast rather than a side table. The
host's own property set does the same in reverse. `OfxHost::fetchSuite`
receives only that property-set handle, so the set carries a back-pointer to
its `Host`, and the suite lookup needs no globals.

## Rendering

For each frame the host calls GetRegionOfDefinition, GetRegionsOfInterest,
GetFramesNeeded, IsIdentity, BeginSequenceRender, Render, EndSequenceRender
and PurgeCaches. Real plugins depend on two host responsibilities:

- The render window is the region of definition clipped to the project
  extent. A generator may declare an infinite region; the first attempt
  turned such a region into an integer overflow and a crash inside the
  plugin.
- A spatial parameter whose default is declared in normalised coordinates is
  scaled by the project size when the instance is created; the Rectangle
  example draws nothing sensible otherwise.

The pixel depth is the first of float, byte and short that the plugin
supports. Each clip's components are the first type listed for that clip,
unless `--components` gives a type that the clip supports. The spec lets a
host pick any supported type, and hosts differ, so `--components` exists to
reproduce a particular host's choice. For example, a plugin that lists alpha
first for its masks but only handles RGBA works on a host that prefers RGBA,
and fails here by default.
Input buffers are converted lazily to the clip's negotiated format when the
plugin fetches them, so a chain of plugins with different depths works. If
IsIdentity returns a clip, the host copies that clip's image and skips Render.
The plugin may also return another time, but the host holds only the frame
being rendered, so it copies that frame and logs this under `--verbose`.

The status a plugin returns means one of three things. kOfxStatOK means the
plugin has given its own reply, kOfxStatReplyDefault means "do what the
specification says", and anything else is an error. The drivers on
`openfx::host::EffectInstance` keep the three cases apart (see the comment
above them). The host stops on an error from Load, the describes,
CreateInstance, the edit brackets and parameter changes, the queries before a
render, IsIdentity and PurgeCaches, just as it does on an error from Render:
it prints `ERROR:` and exits with status 2. An error from SyncPrivateData,
which is sent as the instance is destroyed, can only be reported. If the
overlay's Describe fails, the host leaves the overlay out with a warning,
since the effect works without it.

The host gets the clip preferences in the two steps that `EffectInstance`
offers: `queryClipPreferences()` for the plugin's reply, and
`applyClipPreferences()` to put the preferences on the clips, so the host
sees the reply in between. The host declares no support for multiple clip
depths, and in that case the specification has a plugin leave every clip at
the same depth. A plugin may ask for different clip depths anyway, as the
DepthConverter example does whatever the host says. The host warns about
this, but still gives the plugin what it asked for, since the lazy
conversion makes that free.

For each clip, the host offers its own choice, not whatever an earlier reply
left there, and a default reply restores those choices, since the spec has
the host "use the default values". As the spec lists them, only the output
and the attached inputs get per-clip properties for the plugin to fill in. A
plugin that sets one of these properties for an input without checking that
the input is connected fails here, as it would on a strict host.

`--param` values are applied with BeginInstanceChanged / InstanceChanged /
EndInstanceChanged around each change, as a host must, so that plugins that
cache state on a change behave correctly. A keyframe
(`--param NAME@TIME=VALUE`) sends the same three actions, at the key's time.
The whole parameter-setting phase sits inside one BeginInstanceEdit /
EndInstanceEdit pair, which corresponds to the period when a host's user
could have the effect open in front of them. SyncPrivateData is sent once
more just before the instance is destroyed.

## What the plugin says it needs

Three actions let a host ask a plugin what it will need before the plugin
fetches any images. A host that never sends these actions never finds out
whether a plugin's replies disagree with its behaviour. All three have
drivers on `openfx::host::EffectInstance`. The drivers build the per-clip
out-args that the specification defines for each clip
(`OfxImageClipPropRoI_<clip>`, `OfxImageClipPropFrameRange_<clip>`), and
before the action they seed each one with the default the spec requires. A
plugin that replies for one clip but not another still gets sensible values
back:

- GetRegionsOfInterest, for the render window: the region of each input the
  plugin needs. Clips that the plugin says nothing about keep the requested
  region.
- GetFramesNeeded, for the frame: a 2N-dimensional list of frame ranges per
  input, defaulting to the single frame. An odd dimension is a plugin bug and
  is reported.
- GetTimeDomain, once per instance, for a general or generator effect.

The first two are then used as conformance checks. `fetchImage` warns when
the plugin fetches a clip at a time outside the ranges it declared, or
fetches a clip for which it declared an empty region of interest. A host that
only materialised what was asked for would give that plugin nothing; this
host reports the mismatch instead.

Two deviations from the letter of the specification, both deliberate in a test
host. GetFramesNeeded need only be called when the plugin sets
`kOfxImageEffectPropTemporalClipAccess`; this host always calls it, because a
plugin that replies to it without claiming temporal access is worth knowing
about.
GetTimeDomain is specified for the general context alone; this host also
calls it on a generator, because a generator may have a duration of its own
to report.

## Colour management

OFX 1.5 (`ofxColour.h`) has five styles ordered None < Basic < Core < Full <
OCIO, and `--colour-management none|basic|core` chooses which of them the host
advertises. Full needs a real colour pipeline and OCIO needs the OCIO library,
so neither is offered.

Who writes what, following the specification:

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
| `kOfxImageClipPropColourspace` | the output clip instance | the host, from the GetOutputColourspace answer |

The style is negotiated as the specification describes ("the highest style
supported by both host and plug-in should usually be chosen by the host"), so
the instance gets `min(plugin, host)`. A plugin that asks for Full or OCIO
here gets Core or Basic. That is safe because each style's colourspaces are a
subset of the next style's, and the host logs the downgrade at Debug. A
plugin that declares nothing wants no colour management and gets None. The
ColourSpace examples compute the same minimum themselves in
DescribeInContext, from the host's advertised style, which is only sound
because the host settles on the same result.

The style, the config, the display colourspace and the input clips'
colourspaces are all written before CreateInstance, because a plugin reads
them from its first action onwards (the ColourSpace examples, for instance,
read the style in GetClipPreferences). Colour management does not apply to a
mask clip or to a clip that carries alpha alone, and
`kOfxImageClipPropColourspace` stays unset on those clips, as the
specification requires.

The output colourspace is negotiated right after the clip preferences,
because the plugin's own preferences arrive with the clip preferences, and
because the spec has the action called again whenever anything
colour-related changes. The host offers its working colourspace followed by
the generic `ofx_scene_linear`, which is the fallback the spec recommends
including. A cross-reference result (`OfxColourspace_<clip>`) is resolved to
that clip's colourspace before the host puts it on the output clip, since the
resolved colourspace is what a plugin expects to read back there. The result
is checked against the negotiated style. A colourspace that the style does
not offer is a Warning, but a colourspace that is merely missing from the
host's list is not, because the spec explicitly lets a plugin ignore the
list. A motion-vector plugin, for example, is supposed to return `ofx_raw`
however nicely it was asked.

`openfx/ofxColourspaces.h` carries the style enum and the config's
colourspaces and roles. Only the identifiers are written out in that header.
`IsBasic`, `IsCore` and the encoding come from the config header's own
macros, so the table cannot disagree with the config it describes. The
encoding makes `basicColourspaceFor` possible. By definition, a basic
colourspace is any colourspace with the same encoding and reference space, so
the host can always find the generic stand-in for its working colourspace.
The host needs that stand-in when `--colourspace` gives a colourspace of the
style the host advertises, but the plugin has pinned the negotiation to a
lower style. For example, `--colour-management core --colourspace ACEScct`
against a Basic plugin makes the host report `ofx_scene_log` to the plugin,
and `srgb_display` becomes `ofx_display_sdr`.

What this host does *not* do is convert anything. The colourspace on a clip is
a label on the pixels the host already has. When a plugin asks for an input
in a colourspace that the host is not working in, the host keeps its own
colourspace and logs this at Debug, which is exactly what the spec allows
("In the event that the host
cannot supply images in a requested colourspace, it may supply images in any
valid colourspace. Plug-ins must check `kOfxImageClipPropColourspace`"). The
point here is to drive and check the negotiation, not to grade the pixels.

## Tiles and render scale

`renderFrame(time)` is still the entry point for one frame, and tiling is a
step inside it. `tilesOf()` splits the render window (into a count of tiles
with `--tiles N`, or into tiles of a fixed size with `--tile WxH`), and
`renderTiles()` issues one Render action per tile, all inside the single
BeginSequenceRender / EndSequenceRender pair that the specification requires.
A window that the tiles do not divide evenly is the case worth testing.
`--tiles N` splits the window as evenly as it can, at `i * extent / N`, and
`--tile WxH` fits as many whole tiles as it can and leaves a short tile at the
top and right. Neither pads the window out.

A tile is a *view*, not a buffer of its own. The host allocates one
`ImageBuffer` for the frame and hands the plugin an image whose bounds are the
tile, whose row bytes are the frame's, and whose data pointer is
`pixelData(tile.x1, tile.y1)`. Nothing is copied, nothing is assembled
afterwards, and `kOfxImagePropRegionOfDefinition` still describes the whole
frame, as it must. Input images work the same way, from the region that
`clipGetImage` passes. Their bounds are that region, converted from canonical
to pixel coordinates and clipped to what the clip holds, and their region of
definition is the whole input. A view allocates nothing, so the guard bytes
around the frame buffer still cover every tile.

Views make the interesting failure visible only as a wrong pixel, because a
plugin that reads or writes past its bounds inside the frame corrupts no
memory; instead, it reads its neighbours' pixels. `--check-tiles` exists to
catch this. It renders the frame a second time without tiles, reports the
first pixel where the two renders differ, and fails the run. The host always
returns the tiled result, so the check cannot be passed by reading the rest
of the buffer. This check found that the Support noise generator draws
different noise in each tile.

With render scale, the host has to keep the two coordinate systems apart,
which it had not needed to do before. The project, the region of definition
and spatial parameters are canonical, while the render window and every image
bound are in pixels.
`canonicalToPixel()` is the specification's mapping, `X' = X * SX / PAR` and
`Y' = Y * SY`, rounded outwards. Inputs are resampled by nearest neighbour
(`ImageBuffer::resampled`) into a second buffer on the clip, so the original
stays available for the next render and the guard check covers the buffer the
plugin actually saw. Each buffer records the scale and pixel aspect ratio of
its pixels, so the host resamples only an input that isn't at the render
scale already, such as the source image. An output that the previous plugin
in a chain rendered at that scale passes through unchanged, and the host
works out a clip's region of definition from its buffer in canonical
coordinates. Box filtering would give better pixels, but would make
an `--expect` at a scaled coordinate depend on the filter rather than on the
plugin.

Tiles and render scale both depend on the plugin's declarations of
`kOfxImageEffectPropSupportsTiles` and
`kOfxImageEffectPropSupportsMultiResolution` on the descriptor. A plugin that
declares neither is rendered whole and at scale 1, with an info line, because
the plugin has announced that limitation, and a limitation is not a fault.
Warnings are reserved for a plugin that claims the support and then fails.

## Overlay interacts

An overlay is driven not through the plugin's main entry point but through a
separate entry point that the plugin puts on its effect descriptor
(`kOfxImageEffectPluginPropOverlayInteractV2`, or V1 for an OpenGL overlay).
openfx-cpp therefore models overlays separately.
`openfx::host::InteractDescriptor` holds that entry point and the
"InteractDescriptor" property set, and one `InteractInstance` per effect
instance holds the "InteractInstance" set, parented to the descriptor's set.
Both derive from an `InteractBase` whose pointer *is* the
`OfxInteractHandle`, because `interactGetPropertySet` is called on a
descriptor during Describe and on an instance after that. The instance also
holds the view (viewport size, pixel scale, background and suggested colour),
and writes the view onto its property set as well as into every action's
in-args, since a host must supply those values. The order is the one that
the specification fixes: describe once per effect descriptor, create after
the effect instance, and destroy before the effect instance.

`openfx::host::DrawContext` (`ofxDrawSuiteHost.h`) is the object behind
`OfxDrawContextHandle`. It validates every call against the specification,
and passes the actual drawing to virtual functions that a host implements. A
draw context is open only for the duration of one Draw action, so a plugin
that keeps the handle and draws later is refused with `kOfxStatFailed`. This
host has no display, so instead of drawing,
`testhost::RecordingDrawContext` (`DrawRecorder.h`) implements those virtuals
by appending a `DrawCommand` for each call: colour, line width, stipple, each
primitive with its points, and each text with its position. Each command
carries the state in force when the call was made. `rasterise()` turns the
recorded lines, rectangles, polygons and ellipses into pixels through a plot
callback, and `--draw-out` writes those pixels. Text is recorded but not
drawn, since the font is the host's choice.

`--interact` creates the overlay, and `--pen`, `--key`, `--focus` and
`--draw` script a session in command-line order. The session runs after the
parameters are set and before the frame is rendered, so a pen drag that moves
a parameter shows up in the render. Pen positions are canonical. The viewport
position is derived from the same projection that gives the pixel scale, and
here that projection maps the whole project onto the viewport, so
`--viewport` is the only option that makes the pixel scale anything other
than 1. `kOfxInteractPropSlaveToParam` is honoured: a `--param` that changes
a parameter the interact is slaved to redraws the interact, and so does a
plugin's own `interactRedraw` call once the script has run.

The host drives only V2 overlays. A V1 overlay draws with OpenGL, and if a
host with no GL context sent the overlay the Draw action, the overlay's
OpenGL calls would go nowhere. Several of the Support plugins declare a V1
overlay, so the host reports this and leaves those overlays alone, rather
than fuzzing them into a crash of its own making.

## Diagnostics

- `--verbose` logs every action with its status, every image fetch and
  release, suites the plugin asked for that the host lacks, and property
  anomalies.
- After Render the host reports any image handle the plugin did not release.
- A signal handler prints the plugin and action in flight plus a backtrace
  before re-raising. Plugins do crash, and "SIGSEGV during Render in
  net.sf.openfx.noisePlugin" with frames into the plugin is far more useful
  than exit code 139. The handler is how the infinite-RoD bug was found.

## String lifetimes

The rules for how long a string returned by the host stays valid are still
being settled in issue #273, so the host implements all the candidate rules
rather than one of them. `openfx::host::Strings`
(`openfx/host/ofxStringLifetime.h`) keeps a stack of string stores per
thread: one per entry call in progress, plus one for when no entry call is in
progress. The property and parameter suites hand out strings through these
stores. `Plugin::call`, `InteractDescriptor::call`, setHost and the
multithread suite's threads mark the entry calls, and each plugin write marks
the value that it changed. Host code reads and writes properties through
`PropertySet::hostSuite()` instead of `suite()`, so the host's own reads,
which can happen inside a plugin's suite call, neither count as the plugin's
reads nor expire the plugin's strings. Under a strict lifetime each string is
an `openfx::GuardedText`, a copy in its own memory pages. Expiring the string
remaps those pages as inaccessible, so a stale read faults where it happens,
rather than reading whatever the memory holds by then. AddressSanitizer would
catch the same read only in a sanitized build; the guarded pages catch it in
any build. Expired strings keep their addresses for a while, so if a plugin
passes an expired string back to a set call, the host can refuse the call
without reading the string.

The plugin side is `ofxtest/StringAudit.h`, which wraps any C `OfxPlugin`.
It replaces the suites that the plugin fetches with suites that record and
recheck every string the host returns, and that pass guarded copies of the
plugin's own strings to the host. The wrapper reads the host's memory through
a pipe, so a string that the host has unmapped is reported rather than
causing a fault in the plugin.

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
`$<TARGET_FILE:...>`, which is the plugin's binary inside that bundle, so no
test hard-codes a build path.

pcons builds the host in a C++20 clone of the C++17 environment, and with
`BUILD_PLUGINS=1` declares the same tests as `project.Test()` entries that
run the host against the freshly built bundles. The colour management tests
need the ColourSpace examples, which are built only when CImg and spdlog come
from Conan, so those tests are declared behind the same guard. Tests execute
in the build directory, so their bundle paths are build-relative, and the
host target depends on the bundles, so `pcons test` builds the bundles first.

Because the project's build directory (`build/pcons/<variant>`) differs
from the CLI's default, `pcons test` must be told where the manifest is:
`pcons -B build/pcons/release test`. An explicit `-B` is honoured verbatim by
the build script; only the default is redirected under `build/pcons/`.

## Fuzzing

The randomiser lives in the host (`--randomize SEED`) because it needs the
descriptor: parameter ranges, choice options, optional clips and contexts
are only known after DescribeInContext. The randomiser prints the
equivalent explicit command line, so findings never depend on the seed or the
host version. The campaign itself lives in `fuzz.py`, because a plugin crash
ends the process. The wrapper runs one process per seed and classifies the
outcome from the host's output. It runs each plugin once without
randomisation as a baseline, so that a plugin the host cannot drive at all is
not mistaken for a fuzz finding. It shrinks each distinct failure by dropping
options one at a time, as long as the failure signature persists.

Two detectors matter more than the random inputs: the crash handler, which
attributes a signal to the plugin and action in flight, and the guard bytes
around every image buffer, which turn a plugin's out-of-bounds write into a
named warning after the render instead of a heap-corruption abort later in
the host.

## What building it found

Fixed on the same branch:

- `Examples/Invert/invert.cpp` never released its output image: a second
  declaration of the handle inside the try block shadowed the outer one.
- `kOfxParamPropChoiceEnum` was declared `bool x 1`; it is a string array.
- `kOfxParamPropDimensionLabel` was declared `x 1`; it is one label per
  dimension.
- The accessor generator emitted a getter named `default` (a keyword), and
  in every parameter class silently dropped the parameter-type accessor
  because `OfxParamPropType` and `OfxPropType` both shortened to `type`.
  Colliding names now keep their category prefix, and collisions are
  reported.
- The generated accessor classes collided with the `Image` and `Clip` RAII
  wrappers. The headers are now split by side: common code in `openfx/`,
  plugin-side in `openfx/plugin/` (`openfx::plugin`, accessors in
  `openfx::plugin::propsets`) and host-side in `openfx/host/`
  (`openfx::host`, accessors in `openfx::host::propsets`).
- The generated `ofxPropsMetadata.h` and accessor headers on main included
  `ofxPropsAccess.h` and `ofxSpan.h`, which existed only on the
  props-metadata branch; the support headers are now in the tree.
- Prefix stripping in the generator missed the host, instance, plugin and
  param-host property families, giving names like
  `setImageEffectHostPropIsBackground()`.

Found by fuzzing (`fuzz.py`, 30-60 seeds per plugin), not fixed here:

- The three ColourSpace example plugins crash on small images (a 107x2 or
  109x1 frame with default parameters) because `drawText` writes its label
  through the bottom of the image. The guard bytes catch the label overrun
  as an out-of-bounds write on a 101x114 frame before it becomes a crash.
  (They also crashed on a string-choice value outside the declared enums,
  but the parameter reference says a host should substitute the default in
  that case, which the host does; the fuzzer sends only declared values.)
  Adding `--colour-management` to the randomiser did not turn up anything
  else in them: every crash still shrinks to a small frame, and none of the
  colourspace, region-of-interest or frames-needed checks fired.
- The Support noise generator declares tile support, but its noise is seeded
  per render rather than per pixel, so a tiled frame does not match the same
  frame rendered whole; `--tiles 5 --check-tiles` reports it on any size.
- GPUGain declares alpha output but refuses to render it.
- FLOSS2 (an external plugin) declares 8- and 16-bit support but builds
  float OpenCV matrices over the images, so any depth but float fails. It
  rejects any row padding (OpenCV needs the stride to be a multiple of the
  element size, and a 1-byte pad is not). It segfaults in the general context
  on a 16x91 frame with a large external blemish-mask blur and a mask
  attached, and it intermittently aborts on a 3-pixel-wide 8-bit padded frame
  with skin creation on. Each report carries the minimal command line.

Observed but left alone:

- Several example plugins print through their own logging on load.
- `kOfxInteractPropViewportSize` was removed from the specification in OFX
  1.4, so the `InteractInstance` `@propset` block in `ofxInteract.h` does not
  list it and the generated accessor has no setter for it. The host writes
  the property anyway, for the pre-1.4 plugins that still read it. The store
  creates the property on the first write from its own `@propdef` (declared
  in `ofxOld.h`, as `"OfxInteractPropViewport"`), so its type, dimension and
  value are right.

## Animation

A parameter on the host side of openfx-cpp (`openfx::host::Param`) holds a
`ParamValue` (the doubles, the ints or the string that its kind uses) and,
once keyed, its keys in increasing time order. While there are no keys,
`value(t)` is the static value. With keys, `value(t)` follows the parameter
reference's "Animation" rule for the type. The numeric types interpolate
linearly between the two keys around `t` (the integer types round the
result), every other type holds the value of the key before `t`, and outside
the keys the value of the first or last key holds. `derivative(t)` is the
slope of that segment, and is zero for the held types and outside the keys.
`integral(t1, t2)` cuts the range at every key inside it, so a trapezoid per
piece (a rectangle for a held type) gives the exact area. `setValueAtTime`
adds or replaces a key. `setValue` sets the static value, or, on a parameter
that already has keys, the value at the current time, as the specification
asks of a host. "Current" means the owning effect's `currentTime()`, a
virtual function whose default is the timeline suite's current time. A host
with a timeline per viewer overrides `currentTime()`; this host keeps the
default, since it has a single timeline. The parameter suite is a thin layer
over `Param`. The varargs functions still read and write by kind, the key
functions map onto `numKeys`, `keyTime`, `keyIndex`, `deleteKey`,
`deleteAllKeys` and `copyFrom`, and `kOfxParamPropIsAnimating` tracks whether
there are any keys.

The descriptor's `kOfxParamPropAnimates` determines which types animate. Its
default for each type comes from the same table that gives each type its kind
and arity. The numeric types animate; group, page and push button parameters
cannot; and string, custom, boolean, choice and string-choice parameters
animate only if the plugin asks, because this host does not declare support
for animating them. `setValueAtTime` on a
parameter that does not animate sets the value instead, with a note under
`--verbose`, rather than silently keeping a key the host would never use.

The host renders a sequence with `--frames`: one BeginSequenceRender with the
whole range and the frame step, `renderFrame(t)` per frame, then one
EndSequenceRender. `renderFrame` is still the unit of work, and still
brackets itself when it is called on its own. Inside a sequence, the render
arguments carry the range, the step and
`kOfxImageEffectPropSequentialRenderStatus`, since the host renders from first
to last on one instance and so can promise what
`kOfxImageEffectInstancePropSequentialRender` asks for. The host declares the
same capability for itself. `kOfxImageEffectFrameVarying` is read from the
clip preferences and reported. A caching host would use this flag to decide
whether one rendered frame can stand in for another, but this host renders
every frame it is asked for, as a test tool should.

A chain renders each frame through every effect before moving to the next
frame, because effect N+1's input is effect N's output at that frame.

## Open questions

- Whether the host should require C++20 or the tree should pick up the
  tcb-span dependency so it can stay at C++17 with the rest of the build.
- Keyframe interpolation is linear only: no tangents, no custom parameter
  interpolation through `kOfxParamPropCustomInterpCallbackV1`.
- Real colourspace conversion, which would let the host honour a plugin's
  preferred input colourspace rather than labelling what it has.
