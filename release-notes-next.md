<!--
This is a temporary space to hold changes and release notes for the next release.
When preparing a release, copy this into the release-notes.md and reset this to empty.

-->

# Release Notes - NEXT (upcoming)

This is version NEXT of the OpenFX API.

## Key Features of OpenFX Version NEXT:

- **Unlicensed-render behaviour**: Added `kOfxImageEffectPropBehaviourWhenUnlicensed` so a host can tell plugins whether to fail a render or render anyway (e.g. watermarked) when unlicensed (issue #202).
- **Parameter interpolation types**: Added `kOfxParamInterpType` and related definitions documenting standard keyframe interpolation modes (issue #116).
- **Obsolete plugins**: Added `kOfxImageEffectPluginPropObsolete` so a plugin bundle can mark a plugin as obsolete: available for use in old projects but not offered to users for new use (issue #221).
- **Windows ARM64 packaging**: Defined plugin install locations for Windows on ARM, including the new normative `Win-arm64ec` folder for Arm64EC/Arm64X plug-ins, with most-specific-first DLL search order (issue #160).
- **Linux on Arm packaging**: `Linux-aarch64` is now in the packaging specification's list of architecture folders, for plugins on 64-bit Arm Linux. `add_ofx_plugin` and the pcons build use it there, and use `Linux-x86` for 32-bit x86.
- **Clip display time offset**: Added `kOfxImageClipPropDisplayTimeOffset`, the frame number the host displays for time 0 (e.g. 1001), so a plugin's own UI can show the same frame numbers as the host. Its string value keeps a leading `k` for compatibility with hosts and plugins that already use it (issue #58).
- **Colour-Managed Colour Params**: Added `kOfxParamPropColourManagement`. Lets a plugin declare the colourspace of an RGB/RGBA parameter's values (including its default): `Managed` (ACES2065-1, scene-linear, unclamped) for processing colours, or `SRGB` (sRGB, [0..1]) for display-referred UI colours such as Draw Suite overlays, so a host can interpret and convert them correctly (issue #158).
- **Metal texture rendering**: Added `kOfxImageEffectPropMetalTextureSupported` and `kOfxImageEffectPropMetalTextureEnabled` so a host can pass images to Metal plug-ins as `id<MTLTexture>` instead of `id<MTLBuffer>`, negotiated alongside the existing Metal buffer path. Proposed by Greg Cotten (Video Village); already implemented by Pomfort Livegrade (host) and Video Village Scatter (plug-in) (issue #283).
- **C++ bindings**: Added `openfx-cpp`, a prerelease set of header-only C++17 bindings over the OFX C API, for plugins (`openfx/plugin/`) and hosts (`openfx/host/`). They provide property access that the compiler checks against the specification's metadata, RAII wrappers for images and memory, wrappers for the suites that an image effect normally needs, functions to process an image's pixels on the host's threads, and logging. You can still use the C API directly wherever you need to. CMake provides them as the target `OpenFX::openfx-cpp`, and Conan as the `openfx-cpp` component. The new `CppGain` example plugin uses them. The C++ bindings chapter of the programming guide describes them, and includes a table of equivalents for porting a plugin from the Support library. There are no wrappers yet for the OpenGL render suite, parametric parameters, the dialog suite, or the OCIO and full colour management styles, and the interfaces may still change.
- **Test host**: Added `ofxtesthost` (`TestHost/`), a command-line host for testing plugins. It can describe a plugin, set its parameters, render a frame or a sequence through one plugin or a chain on the CPU, Metal or CUDA, check the resulting pixels, and test overlay interacts. It can also print every property of a plugin (`--dump-props`), limit how long its strings stay valid to one of the rules proposed in issue #273 (`--string-lifetime`), and run a plugin with random settings to look for failures (`--randomize` and `TestHost/fuzz.py`). The new `TestProps` example plugin tests a host: it checks the host's properties and strings, and logs any problems. The CMake build (with `OFX_BUILD_OPENFX_CPP_TESTS`, on by default unless OpenFX is a subdirectory of another project) and the pcons build run the test host against the example plugins as part of their tests. See `TestHost/README.md`.
- **Property metadata**: The headers now contain metadata for every property, property set and action, in `@propdef`, `@propset` and `@actiondef` blocks: each property's type, dimension, default and valid values, which sets it belongs to and who may write it, and each action's arguments (#233). `scripts/gen-props.py` checks the metadata, and generates the property reference pages and the `openfx-cpp` metadata headers from it. `Documentation/README.md` describes the keys and how to add a property.
- **Metadata as JSON**: `include/ofxMetadata.json` contains the same metadata, along with the parameter types, suites, status codes, enums and native colourspaces, so that bindings for other languages don't need to parse the headers. `include/ofxMetadata.schema.json` is a JSON Schema for the file. `Documentation/README.md` describes the contents.

## Behaviour Changes

Changes that existing hosts, plugins or SDK users may need to act on:

- **Project-load semantics**: Hosts are now required to send the `instanceChanged` action with `kOfxPropChangeReason` = `kOfxChangePluginEdited` when a clip or parameter was changed while loading a project (issues #184, #294).
- **Windows ARM64 plugin search**: An Arm64EC host should load plug-ins from the new `Win-arm64ec` folder. An x64 host should detect when it is running under Arm64 emulation and then also check `Win-arm64ec`, preferring a native Arm64EC plug-in there over the x64 plug-in in `Win64`. Plug-in installers should put Arm64EC (or Arm64X) binaries in `Win-arm64ec` and keep x64 binaries in `Win64` (issue #160).
- **HostSupport descriptor inheritance**: An effect instance now inherits `kOfxImageEffectPropSupportsTiles` and the GPU `*RenderSupported` properties from the plugin descriptor instead of overriding them with a hard default, so values set only in describe are honoured (issue #177). The header docs now state this inheritance rule for hosts.
- **Conan package layout**: Restructured the recipe to the standard Conan Center Index layout (headers under `include/`, libs and CMake module under `lib/`, licenses under `licenses/`) (issues #238, #246), and example-only dependencies (OpenGL, CImg, spdlog, OpenCL) are no longer imposed on consumers — they're gated behind a new `build_examples` option (#253).
- **GPU `"needed"`**: `"needed"` is a value of `kOfxImageEffectPropOpenGLRenderSupported` only; a host treats a plugin's `"needed"` on the CUDA, Metal or OpenCL render properties as `"true"` (issue #295).
- **`kOfxImageEffectPropCPURenderSupported` = `"false"`**: In the render actions, the host renders such a plugin only with a GPU API it supports (its other actions, such as `kOfxActionInstanceChanged`, may still get CPU images from `clipGetImage`); a host should not offer it without a GPU API in common; and on older hosts the plugin should fail a render in which no GPU API is enabled (issue #295).

## Fixes in OpenFX Version NEXT:

- Set proper RGBA colour defaults on the colour parameter in the Rectangle example (issue #240).
- Fixed the ColourSpace example to compile under `FMT_ENFORCE_COMPILE_STRING`, with a CI job to keep it that way (issue #236).
- CMake: use `target_compile_features(cxx_std_17)` instead of forcing `CMAKE_CXX_STANDARD`, so consumers can build with a later C++ standard (#234).
- CMake: the `-Wall -Wextra` warning flags now apply on compilers other than MSVC. A typo, `if(!MSVC)` for `if(NOT MSVC)`, had kept them off everywhere.
- `OfxExport` now marks a symbol visible on GCC and Clang as well as exporting it on Windows. The entry points in `ofxCore.h` are declared with it, so plugins built with hidden visibility export `OfxGetPlugin`, `OfxGetNumberOfPlugins` and `OfxSetHost` definitions properly.  The examples no longer need to define `EXPORT` macros.
- Fixed the ColourSpace example's `OfxSetHost` to have the proper signature so it actually gets called.
- Fixed the Invert example never releasing its output image (a shadowed handle variable).
- Fixed the Support Noise example giving a different image when a frame is rendered in tiles: it seeded its noise per render call, and now each pixel's noise depends only on its position, the time and the noise level.
- Fixed the Support GPUGain example failing to render when the host chose Alpha for its output: it declared Alpha output but processes only RGBA, so its output clip now supports only RGBA.
- Fixed the Support Gamma example producing NaNs from negative float input: it now applies the gamma to a value's magnitude and keeps its sign.
- Fixed the Support Retimer example asking for source frames around the output time rather than the retimed source time it then fetches.
- Fixed the Test example failing `kOfxImageEffectActionGetClipPreferences` with `kOfxStatErrBadHandle` because it required `inArgs`, which the spec passes as NULL for that action; it now returns `kOfxStatReplyDefault`, since it sets no preferences.
- Fixed the ChoiceParams example returning `kOfxStatOK` from `kOfxImageEffectActionGetClipPreferences` when it set nothing; it now returns `kOfxStatReplyDefault` unless the host supports multiple clip depths.
- Fixed the ColourSpace example returning `kOfxStatOK` for actions it does not handle, such as `kOfxImageEffectActionGetFramesNeeded`; it now returns `kOfxStatReplyDefault`, as the spec requires.
- Fixed the ColourSpace example declaring its string-choice parameters with no enum values on a host without colour management, and passing a NULL string as the "unspecified" input colourspace on a host with it.
- Fixed the ColourSpace example writing its text overlay past the bottom and left edges of a frame too small to hold it.
- Fixed the ColourSpace example under tiled rendering: it copied the whole source image to the start of each tile, overrunning the output buffer, and drew its text relative to each tile. It now copies only the render window and places the text in the frame.
- Fixed the DepthConverter example asking for an output depth different from its input's on a host that does not support multiple clip depths, and claiming clip preferences it had not set.
- CMake: the Support library is now built with hidden symbol visibility, so plugins built on it export only the OFX entry points rather than hundreds of C++ symbols. Its `OfxGetPlugin` and `OfxGetNumberOfPlugins` definitions inherit `OfxExport` from `ofxCore.h`, and `add_ofx_plugin` now adds `-fvisibility-inlines-hidden` to its `-fvisibility=hidden`.
- CMake: configuring a project no longer writes into `PLUGIN_INSTALLDIR`, which by default is a system folder. `add_ofx_plugin` wrote each plugin's `Info.plist` straight into the installed bundle; it now writes it in the build tree, and `cmake --install` installs it in the bundle with the plugin binary.
- HostSupport: the effect descriptor now defines the plugin-written properties it was missing: `kOfxImageEffectPluginPropObsolete`, `kOfxImageEffectPluginPropOverlayInteractV2`, `kOfxPluginPropParamPageOrder`, `kOfxImageEffectPropCPURenderSupported`, `kOfxImageEffectPropOpenCLSupported`, `kOfxImageEffectPropMetalTextureSupported`, `kOfxOpenGLPropPixelDepth`, `kOfxImageEffectPropNoSpatialAwareness` and the colour management style and configs. A plugin that set one of them in describe got `kOfxStatErrUnknown` from a HostSupport-based host (issue #301).

## Documentation Improvements

- Removed the outdated "Properties by object reference" page; the generated Property Sets reference replaces it (issue #173).
- Moved the 1.1 to 1.2 API changes chapter from the Reference section to the Release Notes section of the documentation.
- Fixed broken links to the Programming Guide by Example (issue #229) and typos in the `ofxGPURender.h` and `ofxParam.h` comments (issues #42, #44).
- Fixed about 60 broken cross-references in the Reference docs, including the "Properties on ..." links, which now go to the generated Property Sets reference, and the links to the multi-type parameter properties such as `kOfxParamPropDefault`. `Documentation/build.sh` no longer hides undefined-label warnings.
- Documented that GPU images are bottom-up like CPU images: row 0 is the bottom row and positive Y points upwards (issue #295).
- Fixed the swapped OpenCL Buffers/Images labels in the `kOfxImageEffectPropOpenCLEnabled` doc (issue #295).
- Documented that a host may leave `kOfxImageClipPropColourspace` without a value until it knows the clip's colourspace, for example until the clip's input is connected. A plugin that reads it in `kOfxActionCreateInstance` should handle `kOfxStatErrBadIndex`, and `kOfxStatErrUnknown` from a host that doesn't define the property at all, such as one without colour management.

## Deprecations

## Detailed List of Changes

- CMake's `add_ofx_plugin` links each plugin with an exported-symbols list on macOS and a version script on Linux, so a plugin exports only `OfxGetNumberOfPlugins`, `OfxGetPlugin` and `OfxSetHost`. Hidden visibility alone can leave libc++ typeinfo or a static library's symbols exported. `openfx_export_entry_points(target)`, in `cmake/OpenFX.cmake`, does this for any plugin target; a CMake project that gets OpenFX from its Conan package has both after `find_package(openfx)`.
- Added a pcons build (`pcons-build.py`), an alternative to CMake, for the libraries, the test host and all plugin bundles, with the same layout as the CMake build.
- Added `SECURITY.md` and fixed stale repository URLs (#242).
- CI: hardened workflows (actions pinned to SHAs, untrusted inputs via env) (#235); updated Conan and pre-authorized future compiler versions so new Xcode/compiler releases don't break builds (#252); pinned the Windows CUDA job to VS2022.
- CI: the CentOS 7 jobs (VFX CY2021 and CY2022) run GitHub's JavaScript actions on a glibc 2.17 build of Node 24, since GitHub's runners no longer have Node 20.

