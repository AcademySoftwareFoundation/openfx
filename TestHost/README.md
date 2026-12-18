<!-- SPDX-License-Identifier: CC-BY-4.0 -->
<!-- Copyright OpenFX and contributors to the OpenFX project. -->
# ofxtesthost: a command-line OpenFX host for testing plugins

`ofxtesthost` loads OpenFX image effect plugins, describes them, sets their
parameters, renders an image through one plugin or a chain of them, and can
check pixels of the result. It is a small, modern C++ host built from the
header-only host building blocks in [openfx-cpp](../openfx-cpp): its property
store, plugin loading, effect model and suites. It does not use the legacy
`HostSupport` library. The test host adds the parts that each host decides
for itself: pixel buffers, the formats to negotiate, and the test tooling.

It is a development tool, not a reference host. It renders on the CPU, or on
request with Metal on macOS or with CUDA; it supports no fields and no other
GPU APIs. Parameters can be animated: each `--param NAME@TIME=VALUE` sets a
keyframe, and `--frames` renders a sequence. On request it renders in tiles
and at a proxy render scale, and it can drive a plugin's overlay interact
from a scripted pen and keyboard session.

## Building

The host is part of the CMake build, under `OFX_BUILD_OPENFX_CPP_TESTS` (on
by default), and of the pcons build (see [install.md](../install.md)):

```sh
scripts/build-cmake.sh -G Ninja Release   # builds build/Release/TestHost/ofxtesthost
                                          # and the plugin bundles in build/Release/plugins
ctest --test-dir build/Release -L host    # runs the host against the bundles

uvx pcons                     # builds build/pcons/release/ofxtesthost
uvx pcons BUILD_PLUGINS=1     # ...and the example and Support plugin bundles
uvx pcons -B build/pcons/release test   # runs the host against the bundles
```

It needs a C++20 compiler. Plugins are loaded from `.ofx.bundle` directories,
bare `.ofx` binaries, or a directory of bundles such as
`build/Release/plugins` or `build/pcons/release/plugins`.

## Usage

```sh
ofxtesthost build/pcons/release/plugins --list

# Every property of a plugin's descriptor, clips and params, to compare
# two plugins' definitions.
ofxtesthost build/pcons/release/plugins/example-Basic.ofx.bundle --dump-props

ofxtesthost build/pcons/release/plugins/example-Basic.ofx.bundle \
    --describe --param scale=2 --fill 0.25,0.25,0.25,1 \
    --expect 5,5,0.5,0.5,0.5,2 --out gain.ppm

# A chain: gain, then invert. --param applies to the most recent --plugin.
ofxtesthost build/pcons/release/plugins \
    --plugin net.sf.openfx.basicPlugin --param scale=2 \
    --plugin net.sf.openfx.invertPlugin \
    --in photo.ppm --out out.pfm

# A sequence: scale animates from 1 to 3 over five frames, one file per frame.
ofxtesthost build/pcons/release/plugins/example-Basic.ofx.bundle \
    --param scale@0=1 --param scale@4=3 --frames 0-4 \
    --out gain.####.ppm --expect 2:5,5,0.5,0.5,0.5,2
```

`ofxtesthost --help` lists every option; `--colour-management` and
`--colourspace` are described under [Colour management](#colour-management)
below. Inputs are P6 PPM or PFM files, a constant colour (`--fill`), or a
ramp (`--ramp`, the default). The input image goes to the effect's main
input, and `--clip NAME=SOURCE` attaches an image to any other clip, such as
a mask (`--clip Mask=fill:0,0,0,0.5`, `--clip Matte=matte.pfm`,
`--clip Aux=input`). The output file's extension selects PPM (8-bit) or PFM
(float). `--expect X,Y,R,G,B,A[,TOL]` checks a pixel and sets the exit status
from the result, which is how the host tests work.
A string-choice value that is not one of the plugin's declared enums is
replaced by the parameter's default, with a warning, as the parameter
reference recommends for a project saved with a since-removed option.

`--param NAME@TIME=VALUE` sets a keyframe rather than the value; repeat it for
as many keys as the parameter needs. Between keys a numeric parameter
interpolates linearly (an integer parameter rounds the result), and every
other type holds the value of the key before the time. Before the first key
and after the last, the value of that first or last key holds. A parameter
type that does not animate -- a boolean, choice, string-choice, string,
custom or bytes parameter, unless the plugin says otherwise -- takes a keyed
`--param` as its plain value, and the host logs this under `--verbose`. A
bytes parameter takes the text of VALUE as its data.
`--press NAME` presses a push button at its place in the order of the
`--param` settings. The host sends InstanceChanged for the button with the
reason kOfxChangeUserEdited, as a user's click does.
`--frames FIRST-LAST` (or `--frames N` for frames 0 to N-1) renders each frame
in turn, with one BeginSequenceRender for the whole range before the frames
and one EndSequenceRender after them, and tells the plugin that the render is
sequential. In a chain, every plugin renders a frame before the next frame
starts. If the `--out` file name contains a run of `#` or a `%04d` field, the
host writes one file per frame; otherwise it writes only the last frame.
`--expect T:X,Y,...` checks a pixel of frame T, and `--expect X,Y,...` checks
the last frame rendered.
`--verbose` traces every action and its status, image fetches and releases,
and property-set anomalies such as a plugin writing a property with the wrong
type or index.
`--threads spawn` makes the multithread suite start new threads for each
`multiThread` call, thread function 0 included, and join them before it
returns, as some hosts do. By default (`--threads pool`), the suite keeps its
threads from one call to the next, and the calling thread runs thread
function 0. Either way, every thread function runs at once on its own thread,
so they may wait for each other. Since thread function 0 may run on the render
thread, a plugin must not hold a lock during render that its thread functions
need; `--threads spawn` helps catch that. A plugin should work either way.

`--without-suite NAME` leaves out every version of a suite, such as
`OfxMemorySuite`, and `--fail-property NAME` makes the plugins' property
suite fail every read of a property's values with `kOfxStatFailed`, while
it still reports the property's dimension. Each may be repeated. Together
they imitate a host with gaps, to check that a plugin copes with one; TestProps
logs each gap and carries on.

If a plugin crashes, the host reports the plugin and the action it was
handling, with a backtrace (on macOS and Linux; on Windows the process just
ends). Image buffers carry guard bytes, so a plugin that writes outside an
image is reported after the render rather than corrupting the heap silently.

## Colour management

`--colour-management none|basic|core` (default `none`) chooses the OFX 1.5
colour management style the host advertises. The full and OCIO styles are not
supported: OCIO would add a dependency on the OCIO library, and full needs a
real colour pipeline. A plugin that asks for either style is given the
highest style the host does offer, as the specification directs.

`--colourspace NAME` sets the colourspace that the host reports for its input
images (by default `ofx_scene_linear` under basic, and `ACEScg` under core).
The name must be one that the chosen style offers. The host doesn't convert
any pixels. The colourspace is only a label on the images the host already
has, so that a plugin's negotiation can be driven and checked without a
colour pipeline behind it.

`--colourspace-on-connect` holds each input clip's `kOfxImageClipPropColourspace`
with no value until its input is connected, and the output clip's until the
plugin chooses it, as a host may that doesn't know a clip's colourspace when it
creates the instance. Reading the property at index 0 then fails with
`kOfxStatErrBadIndex`, so a plugin that reads it in `kOfxActionCreateInstance`
must allow for that.

```sh
ofxtesthost build/pcons/release/plugins/example-ColourSpace.ofx.bundle \
    --plugin io.aswf.openfx.example.ColourspacePluginCore \
    --colour-management core --colourspace ACEScct \
    --param output_colourspace=ACEScg --verbose
```

Under `--verbose` the host traces the whole negotiation: the style it settled
on with the plugin, the config and display colourspace it put on the instance,
the colourspaces the plugin asked for on each input, and the output colourspace
the plugin chose. The host warns if the output colourspace is not one that the
negotiated style offers. `DESIGN.md` describes the rules the host follows.

## Metal

`--gpu metal` (macOS) offers Metal render, as OFX 1.5 defines it. A plugin
that sets `kOfxImageEffectPropMetalRenderSupported` to `"true"`, on its
descriptor or its instance, is rendered with `kOfxImageEffectPropMetalEnabled`
set and the host's `id<MTLCommandQueue>` in
`kOfxImageEffectPropMetalCommandQueue`, in the Render action and in the
sequence actions around it. Each image that the plugin fetches during the
render has an `id<MTLBuffer>` for its data. The buffer holds a copy of the
image's rows, from its first pixel to its last, laid out as on the CPU (with
the same bounds and row bytes, so `--row-padding` and tiles apply). The plugin
may return before its work is done, as the specification allows. The host
waits for the queue to finish before reading the output back, so `--expect`,
`--out` and `--check-tiles` work as they do on the CPU. A plugin that returns
`kOfxStatGPURenderFailed` or `kOfxStatGPUOutOfMemory` from a Metal render is
asked to render the frame again on the CPU, as the specification directs. A
plugin without Metal support renders on the CPU as usual, and `--verbose`
logs each render that uses Metal.

```sh
ofxtesthost build/pcons/release/plugins/example-GPUGain-support.ofx.bundle \
    --gpu metal --param scaleR=2 --fill 0.5,0.25,1,1 --expect 4,4,1,0.25,1,1
```

The guard bytes around CPU images can't catch a Metal kernel that writes
outside its image, so check for out-of-bounds writes on the plugin's CPU path.

## CUDA

`--gpu cuda` offers CUDA render in the same way, where the host was built
with the CUDA toolkit's headers and the machine has an NVIDIA driver. The
host needs only the driver to run. The host loads the driver when CUDA is
requested, and works without the driver otherwise. A plugin that sets
`kOfxImageEffectPropCudaRenderSupported` to `"true"` or `"needed"` is
rendered with `kOfxImageEffectPropCudaEnabled` set, and its images' data are
device pointers to copies of their rows, laid out as for Metal. If the plugin
also sets `kOfxImageEffectPropCudaStreamSupported` to `"true"` or `"needed"`,
the plugin gets the host's stream in `kOfxImageEffectPropCudaStream`;
otherwise the plugin renders on a stream of its own choosing. The host's
memory and stream are in the device's primary context, which is the context
the CUDA runtime uses, as in a typical host built on the runtime API. Before
reading the output back, the host waits for all the work in that context to
finish, and it retries a failed render on the CPU as for Metal.

The host renders on the device with the highest compute capability, or on the
device that `--cuda-device` selects by ordinal or by part of its name, and
reports which device it used. A pcons build with `BUILD_CUDA=1` also builds
GPUGain's CUDA path and tests the host with it:

```sh
ofxtesthost build/pcons/release/plugins/example-GPUGain-support.ofx.bundle \
    --gpu cuda --param scaleR=2 --fill 0.5,0.25,1,1 --expect 4,4,1,0.25,1,1
```

## Tiles and render scale

`--tiles N` renders each frame as N x N Render actions, and `--tile WxH`
renders it in tiles of a fixed size, all inside a single BeginSequenceRender /
EndSequenceRender pair. The output clip's image for each tile is a view into
the frame buffer. The image's bounds are the tile's render window, its row
bytes are the frame's, and its data pointer is offset to the tile's origin. A
plugin that works outside the bounds it was given is therefore working on
pixels outside its tile. `kOfxImagePropRegionOfDefinition` stays the whole
frame. Input images honour the region that `clipGetImage` asks for in the
same way. Their bounds are the requested region, converted from canonical to
pixel coordinates and clipped to the image the clip has, and their region of
definition is again the whole image. A plugin that does not declare
`kOfxImageEffectPropSupportsTiles` gets the whole frame, and the host logs an
info line saying so.

`--check-tiles` renders the frame a second time without tiles. If the two
renders differ, the host reports the first pixel that differs and fails the
run, because an assembled tiled render must equal an untiled one. The host
always returns the frame assembled from the tiles, so a plugin cannot pass the
check by reading the rest of the buffer.

`--render-scale S` (or `SX,SY`) renders at a proxy scale below 1, which
requires `kOfxImageEffectPropSupportsMultiResolution`. The project, the region
of definition and spatial parameters stay in canonical coordinates. The render
window and every image bound are in pixel coordinates, mapped from canonical
by the scale and the pixel aspect ratio (`X' = X * SX / PAR`, `Y' = Y * SY`).
Input images are resampled to the scale by nearest neighbour, and both
`kOfxImageEffectPropRenderScale` and `kOfxImagePropRenderScale` carry the
scale. In a chain, each plugin renders at the scale, and the next plugin gets
that output as it is. So the Rectangle example at `--render-scale 0.5` draws its canonical
corners at half the pixel coordinates.

## Overlay interacts

`--interact` describes and creates the plugin's overlay interact on the
instance, and `--pen`, `--key`, `--focus` and `--draw` script a session with
the interact, in the order they appear on the command line. Each of them
implies `--interact`, so the shortest useful run is:

```sh
ofxtesthost build/pcons/release/plugins/example-DrawSuite.ofx.bundle \
    --pen down 32,32 --pen move 40,44 --pen up 40,44 \
    --draw --expect-draws '>0' --expect-param point=40,44
```

The session runs after the parameters are set and before the frame is
rendered, so a pen drag that moves a parameter is visible in the render and
can be checked with `--expect-param NAME=VALUE`.

Pen positions are in canonical coordinates, and the host derives the matching
viewport positions from them. By default the overlay is drawn in a view of the
whole project, so `kOfxInteractPropPixelScale` is 1 unless `--viewport WxH`
gives a different size. With a smaller viewport, a screen pixel covers more of
the image, and a plugin that sizes its handles in screen pixels draws them
bigger.
`--key down|up|repeat SYM` takes a `kOfxKey_*` name with or without the
prefix (`Escape`, `Left`, `space`), a single printable character, or a raw
keysym number.

The host has no display, so the draw suite records the plugin's calls instead
of drawing. `--draw` prints one line per call: the colour, line width,
stipple, each primitive with its points, and each text with its position.
`--expect-draws N` (or `>N`, `>=N`) sets the exit status from the number of
calls. `--draw-out FILE.ppm` rasterises the lines, rectangles, polygons and
ellipses over the viewport and writes the result. Text is recorded but not
drawn, since the font would be the host's choice.

If the plugin slaved its interact to a parameter
(`kOfxInteractPropSlaveToParam`), a `--param` that changes that parameter
redraws the overlay, and the host logs the redraw. A plugin that asks for a
redraw through the interact suite gets the redraw once the session has run.

Only OFX 1.5 Draw-suite overlays
(`kOfxImageEffectPluginPropOverlayInteractV2`) are driven. A V1 overlay draws
with OpenGL, and this host has no OpenGL context, so the host logs that
and leaves the V1 overlay alone. Several of the Support plugins have a V1
overlay.

## Fuzzing

The spec leaves several host choices open, and plugins tend to assume one
answer, so the test host makes those choices options: `--depth`,
`--components`, `--origin` (the input's bounds and the project offset),
`--row-padding` (row stride larger than the pixels), `--renders`
(re-rendering an instance), `--tiles`, `--render-scale`, `--time`,
`--colour-management`, and `--output-components none`. The last of these
offers the output no components in GetClipPreferences when the host connects
no input, as some hosts do when there is no input to follow. A plugin that
leaves the output with no components is in error, since such a host gives it
images with no pixels. The host connects no input to a generator, nor to an
effect whose main input is optional (such as a general effect's Source) when
`--no-input` leaves that input unconnected. The host asks for the clip
preferences once every input that isn't optional is attached, as the spec
requires. With `--attach-in-steps`, the host attaches the optional inputs one
at a time and asks again after each, as a host does while a user wires up the
effect.
`--randomize SEED` picks all of those, plus the image size, parameter values
within each parameter's declared range (and occasionally at its hard limits
or out of range), keyframes on the parameters that animate, a short frame
range, optional clip connections and the context. Before rendering, it prints
the equivalent explicit command line as `repro:`. A plugin with a Draw-suite
overlay also gets a short pen drag, with the overlay drawn before and after
the drag, and with positions that may fall outside the frame.

`fuzz.py` runs `--randomize` over many seeds, one process per run so that a
crash is just another finding, and reports each distinct failure with the
shortest command line that still reproduces the failure:

```sh
uv run TestHost/fuzz.py build/pcons/release/ofxtesthost build/pcons/release/plugins --runs 100
uv run TestHost/fuzz.py build/pcons/release/ofxtesthost my.ofx.bundle --plugin com.example.Effect --warnings
```

Findings are ranked crash (a signal during an action), error (a failed
action), warning (an unreleased image, an out-of-bounds write, a property
written with the wrong type or index, non-finite output) and timeout. A
plugin that fails without any randomisation is reported once and not fuzzed.

A plugin built with AddressSanitizer needs the sanitizer runtime loaded
into the host process before the plugin, which on macOS means launching the
host with `DYLD_INSERT_LIBRARIES` pointing at `libclang_rt.asan_osx_dynamic.dylib`
(the plugin prints the exact path when the runtime is missing). The shell
cannot pass that variable through the Python interpreter, so give it to the
wrapper directly: `fuzz.py ... --env DYLD_INSERT_LIBRARIES=/path/to/libclang_rt.asan_osx_dynamic.dylib`.

## String lifetimes

OpenFX issue #273 proposes tighter rules for how long a string returned by
the host to a plugin stays valid. The rule is not settled yet, so the test
host and the TestProps plugin can each enforce any of the proposed rules.
Host and plugin vendors can then see how their code fares under each rule:

| Rule | A string the host returns stays valid until |
|---|---|
| `entry-call` | the end of the entry call during which the string was returned (an action, setHost, an interact action or a multithread thread function), or a change to that value by the plugin |
| `same-value` | as `entry-call`, or the plugin reads the same value again on the same thread (the same property and index, or the same parameter at any time) |
| `next-call` | the plugin's next suite call on the same thread that returns a string, or the end of the entry call |

On a thread with no entry call in progress, such as a thread the plugin
started itself, a string lasts until the next suite call on that thread that
returns a string. Under every rule, a string read from the host's own
property set (the set that `setHost` gives the plugin) stays valid until the
plugin is unloaded. A string read from an image's property set expires when
the plugin releases the image. The data of a bytes parameter's value counts
as a string.

**Testing a plugin.** The host returns each string as a copy in its own
memory pages, and makes those pages inaccessible when the rule says the
string has expired. A plugin that reads an expired string faults at that
read, and the host reports the plugin, the action and a backtrace (on macOS
and Linux; on Windows the process just ends). If a plugin passes an expired
string back to a set call, the host refuses the call with a warning.
The rule is `same-value` unless `--string-lifetime RULE` gives another rule.
`--string-lifetime storage` instead returns pointers into the host's own
storage, which stay valid until the value changes.

```sh
ofxtesthost --string-lifetime next-call my.ofx.bundle
```

**Testing a host.** The TestProps plugin (`example-TestProps`) checks the host
instead. With `string-audit = "RULE"` in the `[plugin]` section of the
configuration file (below), the plugin keeps a copy of every string the host
returns. When the rule lets a string expire, the plugin checks that the
host's copy still reads the same. Each mismatch is logged as an error, and a
summary is logged when the plugin is unloaded. Each string that the plugin
passes to the host is a temporary copy whose pages are made inaccessible as
soon as the call returns. A host that kept the pointer instead of copying the
string will then fault when it reads the string. To run TestProps in your own
host, point `OPENFX_TEST_CONFIG` at a file like this before starting the
host:

```toml
[plugin]
log = "info"
string-audit = "same-value"
string-audit-fail = true  # also fail each action in which a string expired early
```

The check compares bytes, so a host that frees a string early but leaves the
memory unchanged will pass the check. To catch that case too, build TestProps
with AddressSanitizer (`uvx pcons -B build/pcons/sanitize SANITIZE=1
BUILD_PLUGINS=1`) and load the sanitizer runtime into the host as described
for fuzzing above. AddressSanitizer then reports a read of the freed string
as a use after free.

## Configuration file

`--config FILE` reads settings from FILE, a TOML file of `[sections]` of
`key = value` lines. The host reads `[host]` and the test plugins read
`[plugin]`. Without `--config`, the host reads the file given by the
`OPENFX_TEST_CONFIG` environment variable, if that variable is set.
`--config` also sets that variable for the plugins the host loads, so one
file configures both the host and the plugins. Options on the command line
override the file, and an unknown key produces a warning.

| Section | Key | Value |
|---|---|---|
| `[host]` | `log` | `debug`, `info`, `warning`, `error` or `off` |
| `[host]` | `string-lifetime` | `same-value` (the default), `entry-call`, `next-call` or `storage`, as `--string-lifetime` |
| `[host]` | `threads` | `pool` (the default) or `spawn`, as `--threads` |
| `[plugin]` | `log` | `debug`, `info`, `warning`, `error` or `off` |
| `[plugin]` | `log-file` | a file to append the log to instead of standard output |
| `[plugin]` | `test-param-animation` | `false` to skip TestProps' keyframe test, which crashes some hosts' parameter suites |
| `[plugin]` | `string-audit` | `entry-call`, `same-value` or `next-call` |
| `[plugin]` | `string-audit-fail` | `true` to fail each action in which a string expired early |

`TestHost/config/string-audit.toml` is the configuration the host tests use
to audit the host's own strings.

## What the host does with a plugin

1. Loads the binary, calls `setHost` and the Load action.
2. Calls Describe, then DescribeInContext for the filter context if the
   plugin supports it, otherwise for general, otherwise for generator
   (`--context` overrides this choice).
3. Creates an instance, creates its overlay interact if it has one and
   `--interact` was given, and applies `--param` values inside one
   BeginInstanceEdit / EndInstanceEdit pair (each change with its own
   BeginInstanceChanged / InstanceChanged / EndInstanceChanged actions).
4. Connects the source image to the `Source` clip (or the first non-mask input)
   and any `--clip` images to their clips, then calls GetClipPreferences, and
   GetOutputColourspace when colour management is on. For a general effect,
   the only context in which the specification allows it, it calls
   GetTimeDomain and logs the result.
5. Renders: GetRegionOfDefinition, GetRegionsOfInterest, GetFramesNeeded,
   IsIdentity, BeginSequenceRender, one Render per tile, EndSequenceRender,
   PurgeCaches. The render window is the region of definition clipped
   to the project, so an infinite region works. The pixel depth is the first
   of float, byte and short that the plugin supports. Each clip gets the first
   component type listed for that clip, unless `--components` gives another
   type that the clip supports. Input images are converted to match. The host
   reports a plugin that then fetches a clip at a frame or over a region that
   the plugin did not request.
6. In a chain, the output image becomes the next plugin's source.
7. With `--frames`, BeginSequenceRender and EndSequenceRender bracket the
   whole range instead, the timeline's current time follows the frame being
   rendered, and the render actions carry the sequential render status, since
   the frames are rendered in order from first to last. The log shows whether
   a plugin declares that it needs sequential rendering or that it is frame
   varying.
8. Destroys the interact, calls SyncPrivateData, destroys the instance and
   unloads the plugin.

The host provides the property, image effect, parameter, memory, multithread
(real threads, pooled or new for each call), message (v1 and v2), progress (v1 and v2), timeline, interact
and draw suites, less any that `--without-suite` leaves out, and advertises
`kOfxImageEffectPropSupportsOverlays`.

## Design notes

Every property set the plugin sees is built from the generated metadata in
`openfx-cpp/include/openfx/ofxPropsBySet.h`. The host looks up the property
set by name (`EffectDescriptor`, `ClipInstance`, `Image`, the parameter sets,
an action's `inArgs`...) and pre-defines every property with the type and
dimension that the specification gives it, except an optional property with
no default, which stays unset until it is written. Host-written values are
then set through the generated `openfx::host::propsets` accessor classes, so
a mistake in a property's name or type in the host code is a compile error. An
instance's property set falls back to the descriptor's property set for
properties that the instance does not define, so a value set in Describe is
visible on the instance.

Handles are pointers to the host's own objects (`PropertySet`, `Clip`,
`Param`, `ParamSet`, `EffectDescriptor`, `EffectInstance`, `Image`), cast to
and from the opaque OFX handle types. Those classes come from openfx-cpp
(`openfx::host`). The test host derives from `Clip`, `Image` and
`EffectInstance` to attach its pixel buffers and its own policy.

If a plugin writes a property that neither the property set nor the metadata
declares, the host refuses the write with `kOfxStatErrUnknown`, as the
specification says, and logs a warning. A property that the metadata declares
but the set does not list is created with the metadata's type. A write of the
wrong type, or past the property's dimension, is also refused with a warning.
Warnings like these are how the test host found the metadata errors that have
been fixed so far.
