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
- **Clip display time offset**: Added `kOfxImageClipPropDisplayTimeOffset`, the frame number the host displays for time 0 (e.g. 1001), so a plugin's own UI can show the same frame numbers as the host. Its string value keeps a leading `k` for compatibility with hosts and plugins that already use it (issue #58).
- **Colour-Managed Colour Params**: Added `kOfxParamPropColourManagement`. Lets a plugin declare the colourspace of an RGB/RGBA parameter's values (including its default): `Managed` (ACES2065-1, scene-linear, unclamped) for processing colours, or `SRGB` (sRGB, [0..1]) for display-referred UI colours such as Draw Suite overlays, so a host can interpret and convert them correctly (issue #158).
- **Metal texture rendering**: Added `kOfxImageEffectPropMetalTextureSupported` and `kOfxImageEffectPropMetalTextureEnabled` so a host can pass images to Metal plug-ins as `id<MTLTexture>` instead of `id<MTLBuffer>`, negotiated alongside the existing Metal buffer path. Proposed by Greg Cotten (Video Village); already implemented by Pomfort Livegrade (host) and Video Village Scatter (plug-in) (issue #283).
- **C++ bindings**: Added `openfx-cpp`, a prerelease set of header-only C++17 bindings over the OFX C API, for plugins (`openfx/plugin/`) and for hosts (`openfx/host/`). They provide compile-time-checked property access generated from the specification's own metadata, RAII wrappers for images and memory, wrappers for every suite that an image effect normally needs, and a small logging facility, while keeping the raw handles accessible. CMake defines them as the target `OpenFX::openfx-cpp`, and Conan packages them as the `openfx-cpp` component. The CMake and pcons builds compile-check every header and run the unit tests at C++17 and C++20. The `CppGain` example plugin, a gain/offset filter that calls no suite directly, is written with the bindings. See `openfx-cpp/include/openfx/README.md` and the C++ bindings chapter of the programming guide. Fields, the OpenGL render suite, parametric parameters, the OpenGL (V1) overlay interacts, the dialog suite and the OCIO and full colour management styles have no wrappers yet, and the interfaces may still change.
- **Test host**: Added `ofxtesthost` (`TestHost/`), a command-line host for testing plugins, built on the `openfx-cpp` host side. It loads plugins, describes them, sets parameters, renders a frame or a sequence through one plugin or a chain, writes PPM/PFM output, checks pixels and drives overlay interacts. `--randomize` and `TestHost/fuzz.py` use it to fuzz a plugin. CMake builds the test host under `OFX_BUILD_OPENFX_CPP_TESTS` (on by default) and runs it against the example plugins as a CTest suite, and the pcons build runs the same tests.
- **Metadata as JSON**: `include/ofxMetadata.json` carries the headers' property, property set, action, parameter type, suite, status code and native colourspace metadata, keyed by C name, so bindings in other languages can read it rather than parse the headers. `scripts/gen-props.py` writes it with the other generated files; `Documentation/README.md` describes its contents.

## Behaviour Changes

Changes that existing hosts, plugins or SDK users may need to act on:

- **Project-load semantics**: Hosts are now required to send the `instanceChanged` action with `kOfxPropChangeReason` = `kOfxChangePluginEdited` when a clip or parameter was changed while loading a project (issue #184).
- **Windows ARM64 plugin search**: An Arm64EC host should load plug-ins from the new `Win-arm64ec` folder. An x64 host should detect when it is running under Arm64 emulation and then also check `Win-arm64ec`, preferring a native Arm64EC plug-in there over the x64 plug-in in `Win64`. Plug-in installers should put Arm64EC (or Arm64X) binaries in `Win-arm64ec` and keep x64 binaries in `Win64` (issue #160).
- **HostSupport descriptor inheritance**: An effect instance now inherits `kOfxImageEffectPropSupportsTiles` and the GPU `*RenderSupported` properties from the plugin descriptor instead of overriding them with a hard default, so values set only in describe are honoured (issue #177). The header docs now state this inheritance rule for hosts.
- **Conan package layout**: Restructured the recipe to the standard Conan Center Index layout (headers under `include/`, libs and CMake module under `lib/`, licenses under `licenses/`) (issues #238, #246), and example-only dependencies (OpenGL, CImg, spdlog, OpenCL) are no longer imposed on consumers — they're gated behind a new `build_examples` option (#253).
- **GPU `"needed"`**: `"needed"` is a value of `kOfxImageEffectPropOpenGLRenderSupported` only. It is no longer listed in the `@propdef` values of the CUDA, CUDA stream, Metal buffer and OpenCL Buffers properties (it was added there after 1.5.1, and the openfx-cpp metadata lists shrink to `"false"` and `"true"`), and a host treats a plugin's `"needed"` on them as `"true"` (issue #295).
- **`kOfxImageEffectPropCPURenderSupported` = `"false"`**: In the render actions, the host renders such a plugin only with a GPU API it supports (its other actions, such as `kOfxActionInstanceChanged`, may still get CPU images from `clipGetImage`); a host should not offer it without a GPU API in common; and on older hosts the plugin should fail a render in which no GPU API is enabled (issue #295).

## Fixes in OpenFX Version NEXT:

- Fixed incorrect enum value names in property metadata (`@propdef`) for several properties, and made the generator reject unknown enum names so this can't regress (issue #247).
- Set proper RGBA colour defaults on the colour parameter in the Rectangle example (issue #240).
- Fixed the ColourSpace example to compile under `FMT_ENFORCE_COMPILE_STRING`, with a CI job to keep it that way (issue #236).
- CMake: use `target_compile_features(cxx_std_17)` instead of forcing `CMAKE_CXX_STANDARD`, so consumers can build with a later C++ standard (#234).
- `scripts/build-cmake.sh` builds the example plugins again. It never asked Conan for their dependencies, which have been behind the `build_examples` option since #253.
- CMake: the `-Wall -Wextra` warning flags now apply on compilers other than MSVC. A typo, `if(!MSVC)` for `if(NOT MSVC)`, had kept them off everywhere.
- `OfxExport` now marks a symbol visible on GCC and Clang as well as exporting it on Windows. The entry points in `ofxCore.h` are declared with it, so plugins built with hidden visibility export `OfxGetPlugin`, `OfxGetNumberOfPlugins` and `OfxSetHost` definitions properly.  The examples no longer need to define `EXPORT` macros.
- Fixed the ColourSpace example's `OfxSetHost` to have the proper signature so it actually gets called.
- Property-set metadata: `kOfxParamPropDefaultCoordinateSystem` is listed on the double parameter sets (it applies to any spatial double parameter), and `kOfxImageEffectInstancePropSequentialRender` on the effect descriptor, which is where a plugin declares its need for sequential rendering.
- Fixed the `@propdef` metadata of `kOfxParamPropChoiceEnum` (a string array, not a bool) and `kOfxParamPropDimensionLabel` (one label per dimension, not one).
- Added missing metadata: the `outArgs` of `kOfxImageEffectActionIsIdentity`, and a property set for the OpenGL texture handle returned by `clipLoadTexture` (#263, #276).
- Fixed the Invert example never releasing its output image (a shadowed handle variable).
- Fixed the Support Noise example giving a different image when a frame is rendered in tiles: it seeded its noise per render call, and now each pixel's noise depends only on its position, the time and the noise level.
- Fixed the Support GPUGain example failing to render when the host chose Alpha for its output: it declared Alpha output but processes only RGBA, so its output clip now supports only RGBA.
- Fixed the Support Gamma example producing NaNs from negative float input: it now applies the gamma to a value's magnitude and keeps its sign.
- Fixed the Support Retimer example asking for source frames around the output time rather than the retimed source time it then fetches.
- Fixed the Test example failing `kOfxImageEffectActionGetClipPreferences` with `kOfxStatErrBadHandle` because it required `inArgs`, which the spec passes as NULL for that action; it now answers `kOfxStatReplyDefault`, since it sets no preferences.
- Fixed the ChoiceParams example answering `kOfxImageEffectActionGetClipPreferences` with `kOfxStatOK` when it set nothing; it now answers `kOfxStatReplyDefault` unless the host supports multiple clip depths.
- Fixed the ColourSpace example answering `kOfxStatOK` to the actions it does not handle, such as `kOfxImageEffectActionGetFramesNeeded`; it now answers `kOfxStatReplyDefault`, as the spec requires of an action a plugin does not trap.
- Fixed the ColourSpace example declaring its string-choice parameters with no enum values on a host without colour management, and passing a NULL string as the "unspecified" input colourspace on one with it.
- Fixed the ColourSpace example writing its text overlay past the bottom and left edges of a frame too small to hold it.
- Fixed the ColourSpace example under tiled rendering: it copied the whole source image to the start of each tile, overrunning the output buffer, and drew its text relative to each tile. It now copies only the render window and places the text in the frame.
- Fixed the DepthConverter example asking for an output depth different from its input's on a host that does not support multiple clip depths, and claiming clip preferences it had not set.
- CMake: the Support library is now built with hidden symbol visibility, so plugins built on it export only the OFX entry points rather than hundreds of C++ symbols. Its `OfxGetPlugin` and `OfxGetNumberOfPlugins` definitions inherit `OfxExport` from `ofxCore.h`, and `add_ofx_plugin` now adds `-fvisibility-inlines-hidden` to its `-fvisibility=hidden`.
- Fixed the `@propdef` metadata of `kOfxImageEffectInstancePropSequentialRender`: it is an int, which may be 0, 1 or 2, not a bool.
- Fixed the `@propset` metadata of `kOfxParamPropHasHostOverlayHandle`: the host sets it, to say it has an overlay handle for the parameter, so the parameter sets now list it as host-written.
- Fixed the `@propset` metadata of `kOfxInteractPropSlaveToParam` and `kOfxPropInstanceData`: the plugin sets both on an interact instance, and its instance data on an effect instance too.
- Marked the action arguments a host may leave out, such as `kOfxImageEffectPropThumbnailRender`, `kOfxImageEffectPropRenderQualityDraft` and the GPU render flags, as optional in their `@actiondef` metadata.
- Marked the effect and clip instance properties a host may leave out as optional in their `@propset` metadata: the colour management properties (`kOfxImageEffectPropOCIOConfig`, `kOfxImageEffectPropOCIODisplay`, `kOfxImageEffectPropOCIOView`, `kOfxImageEffectPropColourManagementStyle`, `kOfxImageEffectPropColourManagementConfig`, `kOfxImageEffectPropDisplayColourspace`, `kOfxImageClipPropColourspace` and `kOfxImageClipPropPreferredColourspaces`), which apply only when the host has colour management, as the host and descriptor sets already said; `kOfxImageEffectPropPluginHandle`; and `kOfxImageClipPropDisplayTimeOffset`, which defaults to 0.
- Gave `kOfxImageEffectPropCPURenderSupported` a `"true"` default and `kOfxImageEffectPropMetalTextureSupported` a `"false"` default in their `@propdef` metadata, as their docs say.
- Fixed the parameter property sets so each parameter type has its own set, named `Param` followed by the type's name: `ParamInteger` (previously `ParamsByte`), `ParamDouble`, `ParamInteger2D`, `ParamDouble3D` and so on. The fragments they share are singular too, such as `ParamCommon` and `ParamValue`. Each of these sets gives the type of its parameter's values in a `valueType` entry, which the generated accessors use for the default and the range. Boolean, Bytes and PushButton parameters have their own sets; string parameters no longer list min and max; 2D and 3D double parameters list `kOfxParamPropDimensionLabel`; parametric parameters no longer list `kOfxParamPropDefault`, since a plugin sets a parametric parameter's default curve through the parametric parameter suite; and `ParamsNormalizedSpatial`, which matched no parameter type, is removed. `scripts/gen-props.py` checks that every parameter type has its set, and that no set lists a property twice.
- Added a `struct` key to the `@propdef` metadata, which says whether a property's values form a point, a range, a rectangle or an RGB colour, since the dimension can't tell a point from a range. The `openfx-cpp` accessors read and write such a property as `OfxPointD`, `OfxRangeD`, `OfxRectI`, `OfxRGBColourD` and so on, and `include/ofxMetadata.json` gives the key. A parameter type's `@propset` gives the struct its values form in a `valueStruct` entry (`point`, `point3D`, `rgb` or `rgba`), and a Boolean parameter's `valueType` is `bool`; the generated `setDefaultValue`, `setMin`, `setMax`, `setDisplayMin` and `setDisplayMax` take that type.
- Cleaned up the `@propdef` metadata: `kOfxParamPropChoiceEnum` gives `introduced` rather than `added`, so the reference now says it is new in 1.5; `kOfxParamPropEnabled` gives `hostOptional` rather than `optional`, like `kOfxPropIcon`, `kOfxPropShortLabel` and `kOfxPropLongLabel`, and the reference shows it; and the `cname` entries, which repeated the name of the `#define` that follows each block, are removed. `scripts/gen-props.py` rejects any key a `@propdef`, `@propset` or `@actiondef` block doesn't define.

## Documentation Improvements

- Removed the outdated "Properties by object reference" page; the generated Property Sets reference replaces it (issue #173).
- Moved the 1.1 to 1.2 API changes chapter from the Reference section to the Release Notes section of the documentation.
- Fixed broken links to the Programming Guide by Example (issue #229) and typos in the `ofxGPURender.h` and `ofxParam.h` comments (issues #42, #44).
- Fixed about 60 broken cross-references in the Reference docs, including the "Properties on ..." links, which now go to the generated Property Sets reference, and the links to the multi-type parameter properties such as `kOfxParamPropDefault`. `Documentation/build.sh` no longer hides undefined-label warnings.
- Documented that GPU images are bottom-up like CPU images: row 0 is the bottom row and positive Y points upwards (issue #295).
- Fixed the swapped OpenCL Buffers/Images labels in the `kOfxImageEffectPropOpenCLEnabled` doc (issue #295).

## Deprecations

## Detailed List of Changes

- Property metadata now lives in inline `@propdef` blocks in the headers (previously a separate YAML file); `scripts/gen-props.py` generates the reference documentation and the `openfx-cpp` metadata headers from it (#233).
- `ofxtesthost` enforces one of the string lifetimes proposed in issue #273: `same-value` by default, or `entry-call`, `next-call` or `storage` when given by `--string-lifetime`. Each string the host returns becomes inaccessible when the rule says the string expires, so a plugin that reads the string later faults at that read. The `TestProps` plugin checks a host's strings against the same rules. Both tools read these settings and their log levels from a shared TOML configuration file (`--config`, `OPENFX_TEST_CONFIG`).
- `ofxtesthost --gpu metal` offers Metal render on macOS. A plugin that supports Metal gets `kOfxImageEffectPropMetalEnabled`, the host's command queue, and Metal buffers for its images. The host reads the output back once the queue finishes, so pixel checks, tiles and row padding work as on the CPU. `--gpu cuda` offers CUDA render in the same way, when the host was built with CUDA 12. The `openfx-cpp` host `RenderArgs` carry the GPU settings into the render actions.
- The `openfx-cpp` host `PropertySet` leaves an optional property that has no default unset until host code or the plugin writes it, so reading it returns `kOfxStatErrUnknown` rather than an empty value.
- Added a pcons build (`pcons-build.py`), an alternative to CMake, for the libraries, the test host and all plugin bundles, with the same layout as the CMake build.
- Added `SECURITY.md` and fixed stale repository URLs (#242).
- CI: hardened workflows (actions pinned to SHAs, untrusted inputs via env) (#235); updated Conan and pre-authorized future compiler versions so new Xcode/compiler releases don't break builds (#252); pinned the Windows CUDA job to VS2022.
- CI: the CentOS 7 jobs (VFX CY2021 and CY2022) run GitHub's JavaScript actions on a glibc 2.17 build of Node 24, since GitHub's runners no longer have Node 20.

