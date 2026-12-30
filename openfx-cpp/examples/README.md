# Examples of the C++ bindings

Each directory here is an example of using `openfx-cpp`, the C++ bindings. Most are complete
plugins that you can start your own from. The C++ bindings chapter of the programming guide
(`Documentation/sources/Guide/ofxCppBindings.rst`) describes the bindings.

## What to read

Start with `invert`. It explains the parts that every plugin has, and the others don't repeat
those comments.

| Directory | What it shows |
| --- | --- |
| `invert` | A small complete filter: describing the plugin and its clips, and rendering each pixel depth |
| `noise-generator` | An effect with no input, with an image that changes on every frame |
| `cross-fade` | A transition: two inputs, and the parameter that the host controls |
| `gain-with-mask` | Parameters in a group, enabling one parameter from another, an optional mask, and telling the host when the effect changes nothing |
| `choice-params` | Choice parameters, and how to add options in a later version without breaking saved projects |
| `retimer` | Using source frames from other times, and changing the length of a clip |
| `interlaced-fields` | Treating the two fields of interlaced video differently |
| `gamma-and-dot` | Two plugins in one binary. `gamma.cpp` handles premultiplied images; `dot.cpp` has an overlay, a region of definition, and positions that allow for the render scale and pixel aspect ratio |
| `gpu-gain` | Rendering with Metal, OpenCL or CUDA, with the CPU as a fallback |

These are for trying things in a host, rather than to copy:

| Directory | What it shows |
| --- | --- |
| `param-behaviour` | Parameters that are secret, disabled or not animated, and a button that analyses the source and sets keyframes |
| `param-types` | Every type of parameter, pages, and a custom control in the parameter panel, which needs OpenGL |

And there are two more that the guide uses:

| Directory | What it shows |
| --- | --- |
| `minimal-plugin` | The shortest filter, which works through the pixels itself |
| `host-specific-props` | How a host defines its own properties, and a plugin uses them |

`shared/` has what several of the plugins use: `pixelMath.h` converts and checks pixels, and
`blendImages.h` mixes two images.

`Examples/CppGain/` also uses the bindings. It combines many features in one plugin: every
pixel depth, colour management, Metal and an overlay.

## Starting your own plugin

1. Copy the directory of the example that is most like your plugin, and the headers that it
   includes from `shared/`.
2. Change its `kIdentifier` to one of your own, such as `com.example.myPlugin`. Projects are
   saved with it, so it can't change after you release the plugin. Then change the label and
   the grouping, which is the menu that the host puts the plugin in.
3. Build it. With the OpenFX source in `openfx/`, this `CMakeLists.txt` is enough for a plugin
   that uses only the CPU:

        cmake_minimum_required(VERSION 3.16)
        project(MyPlugin CXX)

        set(OPENFX openfx)
        add_subdirectory(${OPENFX}/openfx-cpp)
        include(${OPENFX}/cmake/OpenFX.cmake)

        add_library(MyPlugin MODULE plugin.cpp)
        set_target_properties(MyPlugin PROPERTIES PREFIX "" SUFFIX ".ofx"
          CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
        target_compile_features(MyPlugin PRIVATE cxx_std_20)
        target_link_libraries(MyPlugin PRIVATE OpenFX::openfx-cpp)
        openfx_export_entry_points(MyPlugin)

   A host loads plugins from bundles, which are directories with a fixed layout. The packaging
   chapter of the reference (`Documentation/sources/Reference/ofxPackaging.rst`) describes it.

## Building the examples

They need C++20. To build them with the rest of the examples:

    uvx pcons BUILD_PLUGINS=1

or use CMake with `-DBUILD_EXAMPLE_PLUGINS=ON`. `gpu-gain` has Metal on macOS. For the other GPU
APIs, add `BUILD_OPENCL=1` or `BUILD_CUDA=1` with pcons, or `-DOFX_SUPPORTS_OPENCLRENDER=ON` or
`-DOFX_SUPPORTS_CUDARENDER=ON` with CMake. The bundles are called `example-<directory>-cpp`.

`ofxtesthost` renders with a plugin from the command line. For example, this renders a
grey image and checks a pixel of the result:

    ofxtesthost example-invert-cpp.ofx.bundle --fill 0.25,0.25,0.25,1 --expect 3,3,0.75,0.75,0.75,1
