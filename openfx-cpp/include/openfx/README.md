# OpenFX C++ Bindings

`openfx-cpp` is a header-only C++17 library over the OpenFX C API, for plugins and
hosts. It adds property access that the compiler checks against the specification's
metadata, RAII wrappers for images and other resources, exceptions, and a small
logger. Every wrapper calls the same suites as a C plugin or host, and you can use
the C API directly wherever you need to.

The bindings are a prerelease: the headers ship with the SDK, but the interfaces may
still change.

## Documentation

The C++ bindings chapter of the programming guide is the documentation for these
headers. It covers building with them, writing a plugin, porting a plugin from the
Support library, and writing a host. Its source is
[ofxCppBindings.rst](../../../Documentation/sources/Guide/ofxCppBindings.rst), and it
is published with the rest of the
[OpenFX documentation](https://openfx.readthedocs.io/en/latest/Guide).

[README-logging.md](README-logging.md) describes the logger.

## Headers

| Directory | Namespace | For |
|---|---|---|
| `openfx/` | `openfx` | plugins and hosts |
| `openfx/plugin/` | `openfx::plugin` | plugins |
| `openfx/host/` | `openfx::host` | hosts |

With CMake, link to the target:

```cmake
target_link_libraries(my-plugin PRIVATE OpenFX::openfx-cpp)
```

Otherwise, put `openfx-cpp/include` and `include/` on the include path. Before C++20,
the headers also need [tcb-span](https://github.com/tcbrindle/span).

## Examples

- [Example plugins](../../examples): what each one shows, and how to start your own
  plugin from one
- [minimal.cpp](../../examples/minimal-plugin/minimal.cpp): a complete plugin in one
  short file
- [CppGain](../../../Examples/CppGain/cppgain.cpp): a gain filter with every pixel
  depth, multithreading, colour management, Metal render and an overlay
- [TestProps](../../../Examples/TestProps/testProperties.cpp): a plugin that tests a
  host
- [TestHost](../../../TestHost): a command-line host that tests plugins
- [host-specific-props](../../examples/host-specific-props): how a host defines its
  own properties

-------------
Copyright OpenFX and contributors to the OpenFX project.

`SPDX-License-Identifier: BSD-3-Clause`
