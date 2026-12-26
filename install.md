<!-- SPDX-License-Identifier: CC-BY-4.0 -->

# Building OpenFX: Libs and Plugins

OpenFX itself is only a set of C header files, the ones in
[include](include). This repo also includes the C++ support lib,
giving a C++ API on top of the basic C, and two sets of example
plugins; one set with the support lib, one set using the raw C API.
There is also a host support lib for use when creating a new OpenFX
host. These instructions show how to build the support libs and all
the plugins, and install them into your plugin folder.

## Prerequisites

OpenFX uses [cmake](https://cmake.org) and [conan](https://conan.io)
to build. Other dependencies are fetched by conan. The build requires
Conan 2.1.0 or later, and CMake 3.28 or later.

Install cmake:
- Mac: `brew install cmake`
- Windows: `choco install cmake`
- Linux: `apt install cmake`

Install conan (version >= 2.1.0 recommended) using pip (and python3)
- `python3 -mpip install 'conan>=2.1.0'`

# Standard Builds

To build and install everything use [scripts/build-cmake.sh](scripts/build-cmake.sh). 

This should build with the default Visual Studio on Windows and
Makefiles with gcc on Linux and Mac, and install the plugins into the
standard location.

On Windows, you'll need either mingw or git bash to run the shell
script, but all builds are done using the MSVC compiler.


The `build-cmake.sh` script takes a few args:

```
  [-v|-C] [-G Generator] BUILDTYPE CMAKE-ARGS...
  -v: be verbose
  -C: Build examples with OpenCL support
  -G: Use a cmake generator other than the default (e.g. Ninja)
  BUILDTYPE may be Debug or Release (default: Release)
  The rest of the args are passed to cmake.
```

# Manual builds with CMake

The `scripts/build-cmake.sh` script does something like this, if you want to do it manually:

```sh
% cd $TOPLEVEL # where CMakeLists.txt is located
# Install dependencies from conanfile.py, including those of the example plugins
% conan install -s build_type=Release -pr:b=default --build=missing -o build_examples=True .
# Configure cmake to build into Build folder, and build example plugins
% cmake --preset conan-release -DBUILD_EXAMPLE_PLUGINS=TRUE
# Do the build
% cmake --build build/Release --config Release --parallel
# Run the tests
% ctest --test-dir build/Release -C Release --output-on-failure
# Install the plugins locally (may require root privs)
% cmake --build build/Release --target install --config Release
```

The exact preset names and build dirs may vary depending on your OS. Check the build script for details.

Here are some useful parameters you can pass to `cmake` with `-D<parameter>=<value>`:

- `BUILD_EXAMPLE_PLUGINS`: enable/disable building of example plugins (default: OFF)
- `OFX_SUPPORTS_OPENGLRENDER`: enable/disable OpenGL render support (default: ON)
- `OFX_SUPPORTS_OPENCLRENDER`: enable/disable OpenGL render support (default: OFF)
- `OFX_SUPPORTS_CUDARENDER`: enable/disable OpenGL render support (default: OFF)
- `OFX_BUILD_OPENFX_CPP_CHECK`: compile-check the `openfx-cpp` C++ bindings,
  every header at C++17 and C++20 (default: ON, or OFF if OpenFX is a
  subdirectory of another project)
- `OFX_BUILD_OPENFX_CPP_TESTS`: build the `openfx-cpp` unit tests and the
  `ofxtesthost` test host, and register their tests with CTest (default: ON,
  or OFF if OpenFX is a subdirectory of another project)
- `OFX_PLUGIN_BUILD_DIR`: where the build puts the plugin bundles (default:
  `plugins` in the build directory). With a multi-config generator, it must
  contain `$<CONFIG>`.

CMake provides the C++ bindings as the `OpenFX::openfx-cpp` interface target,
for use from this source tree. CMake doesn't install the bindings; to use them
from outside the source tree, use the Conan package. The CMake build also
builds `ofxtesthost`, a small command-line host for exercising plugins (see
[TestHost/README.md](TestHost/README.md)), and, among the example plugins,
`CppGain` and `TestProps`, which are written with the bindings. The test host
and those two plugins build at C++20. Below C++20 the bindings need
`tcb-span`, which the conanfile requires under its `with_tcb_span` option
(default: True). See the C++ bindings chapter of the programming guide
([source](Documentation/sources/Guide/ofxCppBindings.rst)).

# Testing

With `OFX_BUILD_OPENFX_CPP_TESTS` on, the CMake build registers its tests with
CTest:

- `openfx-cpp.NAME` and `openfx-cpp.cxx17.NAME`: the unit tests of the C++
  bindings in `openfx-cpp/tests`, one per source file, built at C++20 and at
  C++17 (label `openfx-cpp`);
- `testhost.NAME`: the unit tests of the test host's own code in
  `TestHost/tests`, one per source file (label `testhost`);
- `host.NAME`: `ofxtesthost` run against the example and Support plugins,
  checking pixels and parameters, when `BUILD_EXAMPLE_PLUGINS` is on (label
  `host`).

The build lays the plugins out as bundles in `build/Release/plugins` (in
`build/plugins/<config>` with a multi-config generator), where a host can
load the bundles without installing them. After `scripts/build-cmake.sh` or the
manual build above:

```sh
% ctest --test-dir build/Release --output-on-failure
% ctest --test-dir build/Release -L host   # only the host tests
```

# Building with pcons

[pcons](https://github.com/DarkStarSystems/pcons) is a Python-configured,
Ninja-based build system, and an alternative to the CMake build.
`pcons-build.py` at the top level builds the OfxHost and OfxSupport
libraries, the test host and the unit tests. Like the CMake build, it
compile-checks the headers of the C++ bindings. Optionally, it also builds
every example and Support plugin, with the same names and bundle layout as
the CMake build.
`pcons test` runs the same tests as CTest. The pcons build needs only `uv`
(which fetches pcons itself) and `conan` on your `PATH`. Its output goes to
`build/pcons/<variant>/`, separate from the CMake tree.

```sh
% uvx pcons                          # OfxHost, OfxSupport and ofxtesthost, release
% uvx pcons --variant=debug          # debug variant, in build/pcons/debug
% uvx pcons BUILD_PLUGINS=1          # all plugin bundles -> build/pcons/release/plugins/
% uvx pcons -B build/pcons/release test   # run the unit tests and the host tests
% uvx pcons BUILD_PLUGINS=1 install  # copy the bundles to the system plugin dir
% uvx pcons run gen-props            # regenerate the property metadata headers and docs
```

Variables such as `BUILD_PLUGINS`, `BUILD_UNIVERSAL` (macOS), `BUILD_OPENCL`,
`BUILD_CUDA` and `PLUGIN_INSTALLDIR` are given as `NAME=value` on the command
line and remembered per build directory; see the script's docstring for the
full list. `uvx pcons explain` shows every target and where each flag came
from.

Test coverage of the bindings, the test host and the plugins written with the
bindings comes from a separate coverage build. `run coverage` runs its tests
and writes the report to `build/pcons/coverage/coverage/index.html`:

```sh
% uvx pcons -B build/pcons/coverage COVERAGE=1 BUILD_PLUGINS=1
% uvx pcons -B build/pcons/coverage run coverage
```

# CI build script
You may also want to look at the [CI build script](.github/workflows/build.yml)
which builds on a wide variety of OSes. It uses ninja for fast builds
and accounts for various special cases, so if you can't get your build
going, check in there.


_Linux dependencies you may need (but conan should provide these):_
```sh
sudo apt install pkg-config libgl-dev
```



