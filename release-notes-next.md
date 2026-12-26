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

## Behaviour Changes

Changes that existing hosts, plugins or SDK users may need to act on:

- **Project-load semantics**: Hosts are now required to send the `instanceChanged` action with `kOfxPropChangeReason` = `kOfxChangePluginEdited` when a clip or parameter was changed while loading a project (issues #184, #294).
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
- Fixed the parameter property sets so every parameter type has one. `ParamsByte`, the set for 1D integer parameters, is renamed `ParamsInt1D`; Boolean, Bytes and PushButton parameters have their own sets; string parameters no longer list min and max; 2D and 3D double parameters list `kOfxParamPropDimensionLabel`; and `ParamsNormalizedSpatial`, which matched no parameter type, is removed.
- HostSupport: the effect descriptor now defines the plugin-written properties it was missing: `kOfxImageEffectPluginPropObsolete`, `kOfxImageEffectPluginPropOverlayInteractV2`, `kOfxPluginPropParamPageOrder`, `kOfxImageEffectPropCPURenderSupported`, `kOfxImageEffectPropOpenCLSupported`, `kOfxImageEffectPropMetalTextureSupported`, `kOfxOpenGLPropPixelDepth`, `kOfxImageEffectPropNoSpatialAwareness` and the colour management style and configs. A plugin that set one of them in describe got `kOfxStatErrUnknown` from a HostSupport-based host (issue #301).
- HostSupport: the default region of definition of a generator, and of a general effect with no required input and no Source connected, is now the project window, from the project offset to the offset plus the project size, rather than the project extent from the origin; they differ when the project has an offset. In the general context, inputs that aren't connected are now ignored, so the region a host reports for an unconnected required input no longer widens the default.
- HostSupport: the default region of definition of a retimer is now the union of the Source clip's regions at the frames on either side of the `SourceTime` parameter's value, as the spec says. It used the frames around the output time.
- HostSupport: choice parameters now define `kOfxParamPropChoiceOrder`. A plugin that set it got `kOfxStatErrUnknown`. A host that shows options in that order reads it from the parameter's properties. Once a plugin has added the options, it may set the order of only some; the others have their index, the default.
- HostSupport: a host can now say that it supports OpenCL Images, and pass a plugin their handles. The host descriptor defines `kOfxImageEffectPropOpenCLSupported`, "false" until the host sets it, and an `Image` defines `kOfxImageEffectPropOpenCLImage`, NULL until the host sets it to the image's `cl_mem`. Neither existed, so setting them did nothing.
- HostSupport: the CUDA, CUDA stream, Metal, OpenCL and CPU render properties are now defined whether or not it is built with `OFX_SUPPORTS_OPENGLRENDER`, which controls only OpenGL. The host descriptor's CUDA, CUDA stream, Metal and OpenCL Buffers flags are declared read-only, as its OpenGL flag is. The host descriptor and effect instances now also define `kOfxImageEffectPropMetalTextureSupported` and `kOfxImageEffectPropCPURenderSupported`: before, a host couldn't say it supports Metal textures, and a plugin that set the flag on an instance got `kOfxStatErrUnknown`. A plugin cache written before this update may not have the values a plugin set, so a host should change the version it passes to `setCacheVersion` when it takes the update.
- HostSupport: builds on 64-bit Arm Linux, where `ofxhBinary.h` stopped the build because it didn't recognize the architecture, and looks for plugins there in a bundle's `Linux-aarch64` folder.
- HostSupport: a bundle whose file name starts with `@` is now ignored, as the packaging specification requires. Only other directories with such names were.
- HostSupport: a plugin whose API, or version of it, the host doesn't support is now skipped, as the spec requires, and the other plugins in its binary are still found. Before, scanning such a binary failed an assertion, or crashed in a release build.

## Documentation Improvements

- Removed the outdated "Properties by object reference" page; the generated Property Sets reference replaces it (issue #173).
- Moved the 1.1 to 1.2 API changes chapter from the Reference section to the Release Notes section of the documentation.
- Fixed the Image Processing Architectures chapter's description of the project window: its bottom left corner is at the project offset, not at the origin, as the coordinate systems chapter says.
- Fixed broken links to the Programming Guide by Example (issue #229) and typos in the `ofxGPURender.h` and `ofxParam.h` comments (issues #42, #44).
- Fixed about 60 broken cross-references in the Reference docs, including the "Properties on ..." links, which now go to the generated Property Sets reference, and the links to the multi-type parameter properties such as `kOfxParamPropDefault`. `Documentation/build.sh` no longer hides undefined-label warnings.
- The default region of definition in the general context and the default time domain now say that only connected inputs count.
- Documented that GPU images are bottom-up like CPU images: row 0 is the bottom row and positive Y points upwards (issue #295).
- Fixed the swapped OpenCL Buffers/Images labels in the `kOfxImageEffectPropOpenCLEnabled` doc (issue #295).

## Deprecations

## Detailed List of Changes

- Property metadata now lives in inline `@propdef` blocks in the headers (previously a separate YAML file); `scripts/gen-props.py` generates the reference documentation and the `openfx-cpp` metadata headers from it (#233).
- Added `SECURITY.md` and fixed stale repository URLs (#242).
- CI: hardened workflows (actions pinned to SHAs, untrusted inputs via env) (#235); updated Conan and pre-authorized future compiler versions so new Xcode/compiler releases don't break builds (#252); pinned the Windows CUDA job to VS2022.
- CI: the CentOS 7 jobs (VFX CY2021 and CY2022) run GitHub's JavaScript actions on a glibc 2.17 build of Node 24, since GitHub's runners no longer have Node 20.

