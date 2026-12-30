<!-- SPDX-License-Identifier: CC-BY-4.0 -->
<!-- Copyright OpenFX and contributors to the OpenFX project. -->
# ofxtesthost: a command-line OpenFX host for testing plugins

`ofxtesthost` loads OpenFX image effect plugins, describes them, sets their
parameters, renders an image through one plugin or a chain of them, and can
check pixels of the result. It is a small C++ host built on the header-only
host classes in [openfx-cpp](../openfx-cpp), which provide the property store,
plugin loading, effect model and suites. It does not use the `HostSupport`
library. The test host adds the pixel buffers, the choice of image formats,
and the test tooling.

It is a development tool, not a reference host. It renders on the CPU, or on
request with Metal on macOS or with CUDA; it supports no fields and no other
GPU APIs. Parameters can be animated: each `--param NAME@TIME=VALUE` sets a
keyframe, and `--frames` renders a sequence. It can also render in tiles or at
a proxy render scale, and test a plugin's overlay interact with scripted pen
and keyboard events.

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

If a string-choice value is not one of the plugin's declared enums, the host uses
the parameter's default and logs a warning. The parameter reference recommends
this for a project that was saved with an option that no longer exists.

`--param NAME@TIME=VALUE` sets a keyframe. Repeat it for as many keys as you
need. Between keys, a numeric parameter interpolates linearly (an integer
parameter rounds the result), and any other type keeps the value of the previous
key. Before the first key and after the last, the parameter has that key's value.
Some types don't animate unless the plugin says so: boolean, choice,
string-choice, string, custom and bytes. For those, the host sets the plain value
instead, and logs this under `--verbose`. For a bytes parameter, the text of
VALUE is the data.

`--press NAME` presses a push button. Buttons are pressed and parameters are set
in the order of the options on the command line. The host sends InstanceChanged
for the button with the reason kOfxChangeUserEdited, as it would for a user's
click.

`--frames FIRST-LAST` (or `--frames N` for frames 0 to N-1) renders each frame in
turn. The host sends one BeginSequenceRender for the whole range before the first
frame and one EndSequenceRender after the last, and tells the plugin that the
render is sequential. In a chain, every plugin renders a frame before the next
frame starts. If the `--out` file name contains a run of `#` or a `%04d` field,
the host writes one file per frame; otherwise it writes only the last frame.
`--expect T:X,Y,...` checks a pixel of frame T, and `--expect X,Y,...` checks the
last frame rendered.

`--verbose` logs every action and its status, image fetches and releases, and
property errors, such as a plugin writing a property with the wrong type or index.

`--threads spawn` makes the multithread suite start new threads for each
`multiThread` call, including one for thread function 0, and join them before it
returns, as some hosts do. By default (`--threads pool`), the suite keeps its
threads from one call to the next, and thread function 0 runs on the calling
thread. In both modes the thread functions all run at the same time, so they can
wait for each other. Because thread function 0 may run on the calling thread, a
plugin must not hold a lock that its thread functions need while it calls
`multiThread`; `--threads spawn` helps you find a plugin that does.

Two options imitate a host that doesn't support everything, so that you can test
how a plugin handles it. You can repeat both. TestProps logs what is missing and
continues.

- `--without-suite NAME` leaves out every version of a suite, such as
  `OfxMemorySuite`.
- `--fail-property NAME` makes every read of that property's values fail with
  `kOfxStatFailed`. The plugin can still get the property's dimension.

If a plugin crashes, the host reports the plugin and the action it was
handling, with a backtrace (on macOS and Linux; on Windows the process just
ends). Image buffers are surrounded by guard bytes, so the host can report a
plugin that writes outside an image.

## Colour management

`--colour-management none|basic|core` (default `none`) chooses the OFX 1.5
colour management style the host advertises. The full and OCIO styles are not
supported: OCIO would add a dependency on the OCIO library, and full needs a
real colour pipeline. If a plugin asks for either one, the host uses the
highest style it supports, as the specification says.

`--colourspace NAME` sets the colourspace that the host reports for its input
images (by default `ofx_scene_linear` under basic, and `ACEScg` under core).
The name must be one that the chosen style offers. The host doesn't convert
any pixels. It only labels its images with the colourspace, which is enough to
test how a plugin negotiates.

With `--colourspace-on-connect`, each input clip's `kOfxImageClipPropColourspace`
has no value until the input is connected, and the output clip's has no value
until the plugin chooses its colourspace. A host may do this if it doesn't know
the colourspaces when it creates the instance. Until then, reading index 0 of the
property fails with `kOfxStatErrBadIndex`, so a plugin that reads it in
`kOfxActionCreateInstance` must handle that error.

```sh
ofxtesthost build/pcons/release/plugins/example-ColourSpace.ofx.bundle \
    --plugin io.aswf.openfx.example.ColourspacePluginCore \
    --colour-management core --colourspace ACEScct \
    --param output_colourspace=ACEScg --verbose
```

With `--verbose`, the host logs the negotiation: the style, the instance's
config and display colourspace, the colourspaces the plugin asked for on each
input, and the output colourspace the plugin chose. The host warns if the
negotiated style doesn't include that output colourspace. `DESIGN.md`
describes the rules the host follows.

## Metal

`--gpu metal` (macOS) enables Metal render, as OFX 1.5 defines it. The host uses
it for a plugin that sets `kOfxImageEffectPropMetalRenderSupported` to `"true"` on
its descriptor or its instance:

- In the Render action and the sequence actions around it,
  `kOfxImageEffectPropMetalEnabled` is set, and
  `kOfxImageEffectPropMetalCommandQueue` is the host's `id<MTLCommandQueue>`.
- The data of each image that the plugin fetches is an `id<MTLBuffer>` with a copy
  of the image's rows. The bounds and row bytes are the same as on the CPU, so
  `--row-padding` and tiles work as usual.
- The plugin may return before its work is done, as the specification allows. The
  host waits for the queue to finish before it reads the output, so `--expect`,
  `--out` and `--check-tiles` work as they do on the CPU.
- If the plugin returns `kOfxStatGPURenderFailed` or `kOfxStatGPUOutOfMemory`, the
  host asks it to render the frame again on the CPU, as the specification says.

A plugin without Metal support renders on the CPU. `--verbose` logs each render
that uses Metal.

```sh
ofxtesthost build/pcons/release/plugins/example-GPUGain-support.ofx.bundle \
    --gpu metal --param scaleR=2 --fill 0.5,0.25,1,1 --expect 4,4,1,0.25,1,1
```

The guard bytes around CPU images can't catch a Metal kernel that writes
outside its image, so check for out-of-bounds writes on the plugin's CPU path.

## CUDA

`--gpu cuda` enables CUDA render in the same way. The host must be built with the
CUDA toolkit's headers, and the machine needs an NVIDIA driver. The host loads the
driver only if you ask for CUDA.

- A plugin that sets `kOfxImageEffectPropCudaRenderSupported` to `"true"` or
  `"needed"` is rendered with `kOfxImageEffectPropCudaEnabled` set. The data of
  each image is a device pointer to a copy of its rows, with the same layout as on
  the CPU.
- If the plugin also sets `kOfxImageEffectPropCudaStreamSupported` to `"true"` or
  `"needed"`, it gets the host's stream in `kOfxImageEffectPropCudaStream`.
  Otherwise the plugin chooses the stream.
- The host's memory and stream are in the device's primary context, which is the
  one the CUDA runtime API uses.
- The host waits for all the work in that context to finish before it reads the
  output. It retries a failed render on the CPU, as for Metal.

The host renders on the device with the highest compute capability, or on the
device that `--cuda-device` selects by ordinal or by part of its name, and
reports which device it used. A pcons build with `BUILD_CUDA=1` also builds
GPUGain's CUDA path and tests the host with it:

```sh
ofxtesthost build/pcons/release/plugins/example-GPUGain-support.ofx.bundle \
    --gpu cuda --param scaleR=2 --fill 0.5,0.25,1,1 --expect 4,4,1,0.25,1,1
```

## Tiles and render scale

`--tiles N` renders each frame as N x N Render actions, and `--tile WxH` renders
it in tiles of a fixed size. All the tiles are between one BeginSequenceRender and
one EndSequenceRender.

The output clip's image for each tile is a view into the frame buffer. Its bounds
are the tile's render window, its row bytes are the frame's, and its data pointer
is the address of the tile's first pixel. `kOfxImagePropRegionOfDefinition` is
still the whole frame. If a plugin works outside the image's bounds, it changes
pixels that belong to another tile.

Input images work the same way, using the region that the plugin passes to
`clipGetImage`. Their bounds are that region, converted from canonical to pixel
coordinates and clipped to the clip's image, and their region of definition is the
whole image.

If a plugin does not declare `kOfxImageEffectPropSupportsTiles`, the host renders
the whole frame at once and logs an info message.

`--check-tiles` renders the frame a second time without tiles. The two renders
should be the same. If they differ, the host reports the first pixel that differs
and fails the run.

`--render-scale S` (or `SX,SY`) renders at a proxy scale below 1, which
requires `kOfxImageEffectPropSupportsMultiResolution`. The project, the region
of definition and spatial parameters stay in canonical coordinates. The render
window and every image bound are in pixel coordinates, mapped from canonical
by the scale and the pixel aspect ratio (`X' = X * SX / PAR`, `Y' = Y * SY`).
For example, at `--render-scale 0.5` the Rectangle example draws its corners
at half the pixel coordinates. Input images are resampled to the scale by
nearest neighbour, and both `kOfxImageEffectPropRenderScale` and
`kOfxImagePropRenderScale` are set to the scale. In a chain, every plugin
renders at the scale, so the images between plugins aren't resampled.

## Overlay interacts

`--interact` describes and creates the plugin's overlay interact on the
instance, and `--pen`, `--key`, `--focus` and `--draw` script a session with
the interact, in the order they appear on the command line. Each of them
implies `--interact`. For example:

```sh
ofxtesthost build/pcons/release/plugins/example-DrawSuite.ofx.bundle \
    --pen down 32,32 --pen move 40,44 --pen up 40,44 \
    --draw --expect-draws '>0' --expect-param point=40,44
```

The session runs after the parameters are set and before the frame is
rendered, so a pen drag that moves a parameter is visible in the render and
can be checked with `--expect-param NAME=VALUE`.

Pen positions are in canonical coordinates, and the host calculates the viewport
positions from them. By default the view shows the whole project at one screen
pixel per image pixel, so `kOfxInteractPropPixelScale` is 1. `--viewport WxH` sets
a different size. In a smaller viewport, a screen pixel covers more of the image,
so a plugin that sizes its handles in screen pixels draws them bigger.

`--key down|up|repeat SYM` sends a key action. SYM is a `kOfxKey_*` name with or
without the prefix (`Escape`, `Left`, `space`), a single printable character, or a
raw keysym number.

The host has no display, so the draw suite records the plugin's calls instead
of drawing. `--draw` prints one line per call: the colour, line width,
stipple, each primitive with its points, and each text with its position.
`--expect-draws N` (or `>N`, `>=N`) sets the exit status from the number of
calls. `--draw-out FILE.ppm` rasterises the lines, rectangles, polygons and
ellipses over the viewport and writes the result. Text is recorded but not
drawn, since the font is the host's choice.

If the plugin slaved its interact to a parameter (`kOfxInteractPropSlaveToParam`)
and `--param` changes that parameter, the host redraws the overlay and logs the
redraw. If a plugin asks for a redraw through the interact suite, the host redraws
the overlay at the end of the session.

The host supports only overlays that use the OFX 1.5 Draw suite
(`kOfxImageEffectPluginPropOverlayInteractV2`). A V1 overlay draws with OpenGL,
and this host has no OpenGL context, so it logs a message and doesn't create the
overlay. Several of the Support plugins have a V1 overlay.

## Fuzzing

The specification leaves several choices to the host, and a plugin may work with
only some of them. The test host has an option for each:

| Option | Choice |
|---|---|
| `--depth`, `--components` | the pixel format |
| `--origin` | the input's bounds and the project offset |
| `--row-padding` | extra bytes at the end of each row |
| `--renders` | how many times to render an instance |
| `--tiles`, `--render-scale`, `--time` | how, and at what time, to render |
| `--colour-management` | the colour management style |
| `--output-components none` | offer no components for the output in GetClipPreferences if no input is connected |
| `--attach-in-steps` | connect the optional inputs one at a time |

With `--output-components none`, the plugin must set the output's components
itself. Some hosts work this way, since they have no input to take the components
from. If the plugin doesn't set them, that is an error, because its images would
have no pixels. The host doesn't connect an input to a generator. With
`--no-input`, it also doesn't connect one to an effect whose main input is
optional, such as a general effect's Source.

The host asks for the clip preferences after it has connected every input that
isn't optional, as the specification requires. With `--attach-in-steps`, it asks
again after it connects each optional input, as a host does while a user connects
the effect.

`--randomize SEED` chooses all of those at random, and also:

- the image size and the context
- parameter values within each parameter's declared range, and occasionally at its
  hard limits or out of range
- keyframes for the parameters that animate, and a short frame range
- which optional clips are connected
- for a plugin with a Draw-suite overlay, a short pen drag that may go outside the
  frame, with the overlay drawn before and after it

Before rendering, it prints the equivalent explicit command line as `repro:`.

`fuzz.py` runs the host with `--randomize` for many seeds, in a separate process
each time so that it can continue after a crash. It reports each distinct failure
with the shortest command line it can find that reproduces it:

```sh
uv run TestHost/fuzz.py build/pcons/release/ofxtesthost build/pcons/release/plugins --runs 100
uv run TestHost/fuzz.py build/pcons/release/ofxtesthost my.ofx.bundle --plugin com.example.Effect --warnings
```

Findings are ranked crash (a signal during an action), error (a failed
action), warning (an unreleased image, an out-of-bounds write, a property
written with the wrong type or index, non-finite output) and timeout. If a
plugin fails without any random settings, `fuzz.py` reports that once and
doesn't test the plugin further.

A plugin built with AddressSanitizer needs the sanitizer runtime loaded
into the host process before the plugin, which on macOS means launching the
host with `DYLD_INSERT_LIBRARIES` pointing at `libclang_rt.asan_osx_dynamic.dylib`
(the plugin prints the exact path when the runtime is missing). The shell
cannot pass that variable through the Python interpreter, so give it to the
wrapper directly: `fuzz.py ... --env DYLD_INSERT_LIBRARIES=/path/to/libclang_rt.asan_osx_dynamic.dylib`.

## String lifetimes

OpenFX issue #273 proposes stricter rules for how long a string that a host
returns to a plugin stays valid. The rule hasn't been decided yet, so the test
host and the TestProps plugin can each apply any of the proposed ones. You can use
them to see whether your plugin or host works under each rule:

| Rule | A string the host returns stays valid until |
|---|---|
| `entry-call` | the end of the entry call during which the string was returned (an action, setHost, an interact action or a multithread thread function), or a change to that value by the plugin |
| `same-value` | as `entry-call`, or the plugin reads the same value again on the same thread (the same property and index, or the same parameter at any time) |
| `next-call` | the plugin's next suite call on the same thread that returns a string, or the end of the entry call |

On a thread with no entry call in progress, such as a thread that the plugin
started, a string stays valid until the next suite call on that thread that
returns a string. Under every rule, a string read from the host's own property
set (the set that `setHost` gives the plugin) stays valid until the plugin is
unloaded. A string read from an image's property set expires when the plugin
releases the image. The data of a bytes parameter's value counts as a string.

**Testing a plugin.** The host returns each string as a copy in its own memory
pages, and makes those pages inaccessible when the rule says the string has
expired. If the plugin reads an expired string, it crashes immediately, and
the host reports the plugin, the action and a backtrace (on macOS and Linux;
on Windows the process just ends). If a plugin passes an expired string back
to a set call, the call fails and the host logs a warning. The rule is
`same-value` unless `--string-lifetime RULE` gives another rule.
`--string-lifetime storage` instead returns pointers into the host's own
storage, which stay valid until the value changes.

```sh
ofxtesthost --string-lifetime next-call my.ofx.bundle
```

**Testing a host.** You can use the TestProps plugin (`example-TestProps`) to test
a host. Set `string-audit = "RULE"` in the `[plugin]` section of the configuration
file (below).

- The plugin keeps a copy of every string that the host returns. When the rule
  lets a string expire, the plugin checks that the host's string is still the same.
  It logs each mismatch as an error, and logs a summary when it is unloaded.
- Each string that the plugin passes to the host is a temporary copy, which becomes
  inaccessible as soon as the call returns. If the host kept the pointer instead of
  copying the string, it will crash when it reads the string.

To run TestProps in your own host, set `OPENFX_TEST_CONFIG` to the path of a file
like this before you start the host:

```toml
[plugin]
log = "info"
string-audit = "same-value"
string-audit-fail = true  # also fail each action in which a string expired early
```

The plugin compares the text of the strings, so it can't detect a host that
frees a string early if the memory hasn't changed. To detect that too, build
TestProps with AddressSanitizer
(`uvx pcons -B build/pcons/sanitize SANITIZE=1 BUILD_PLUGINS=1`) and load the
sanitizer runtime into the host as described for fuzzing above.
AddressSanitizer then reports a read of the freed string as a use after free.

## Configuration file

`--config FILE` reads settings from a TOML file, with `key = value` lines in
`[sections]`. The host reads `[host]` and the test plugins read `[plugin]`.
Without `--config`, the host reads the file given by the `OPENFX_TEST_CONFIG`
environment variable, if it is set. `--config` also sets that variable for the
plugins, so one file configures both the host and the plugins. Options on the
command line override the file, and an unknown key gives a warning.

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

The host's own tests use `TestHost/config/string-audit.toml`.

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
   PurgeCaches. The render window is the region of definition clipped to the
   project, so an infinite region works. The pixel depth is the first of
   float, byte and short that the plugin supports. Each clip gets the first
   component type listed for that clip, unless `--components` gives another
   type that the clip supports. Input images are converted to match. The host
   warns if the plugin fetches a clip at a frame that it did not request, or a
   clip for which it requested an empty region.
6. In a chain, the output image becomes the next plugin's source.
7. With `--frames`, sends BeginSequenceRender before the first frame and
   EndSequenceRender after the last, and sets the timeline's current time to each
   frame as it is rendered. The render actions' arguments say that the render is
   sequential. The log shows whether a plugin declares that it needs sequential
   rendering or that it is frame varying.
8. Destroys the interact, calls SyncPrivateData, destroys the instance and
   unloads the plugin.

The host provides the property, image effect, parameter, memory, multithread,
message (V1 and V2), progress (V1 and V2), timeline, interact and draw suites,
except any that you leave out with `--without-suite`. It sets
`kOfxImageEffectPropSupportsOverlays`.

## Design notes

See [DESIGN.md](DESIGN.md) for how the host is built and the reasons for its main
design decisions.
