# /// script
# requires-python = ">=3.11"
# dependencies = ["pcons>=0.34"]
# ///
# Copyright OpenFX and contributors to the OpenFX project.
# SPDX-License-Identifier: BSD-3-Clause
"""pcons build for OpenFX. It builds the OfxHost and OfxSupport libraries and
the ofxtesthost test host. Optionally it also builds every example and Support
plugin as an installable .ofx.bundle, with tests that run the test host
against those plugins.

This is a developer convenience alongside the canonical CMake build
(see install.md). Output goes under build/pcons/<variant>/, so it never
collides with CMake's build/<Variant>/ tree.

Usage:
    uvx pcons                        # OfxHost + OfxSupport + ofxtesthost (release)
    uvx pcons --variant=debug        # debug build
    uvx pcons BUILD_PLUGINS=1        # also build all plugin bundles
    uvx pcons -B build/pcons/release test   # run the test host against them
    uvx pcons BUILD_PLUGINS=1 install   # copy bundles to the system plugin dir
    uvx pcons run gen-props          # regenerate the property metadata headers/docs
    uvx pcons -B build/pcons/coverage run coverage   # test and report a COVERAGE=1 build
    uvx pcons explain                # show every target and where its flags came from

`pcons test` looks for its manifest in the CLI's build directory, so point it
at the variant's directory with -B (which is also fine for building).

Variables (VAR=value on the command line; each persists per build dir):
    BUILD_PLUGINS     build every plugin bundle (default: false)
    BUILD_UNIVERSAL   macOS x86_64 + arm64 binaries (default: false)
    MACOS_MIN         the oldest macOS the binaries run on (default: 11.0)
    BUILD_OPENCL      OpenCL support in GPUGain and gpu-gain (default: false)
    BUILD_CUDA        CUDA support in GPUGain and gpu-gain; needs nvcc (default: false)
    PLUGIN_INSTALLDIR where `install` puts the bundles
                      (default: the OS plugin directory, as CMake uses)
    SANITIZE          build everything with AddressSanitizer and
                      UndefinedBehaviorSanitizer (default: false)
    CLANG_TIDY        run clang-tidy alongside every compile, with the checks
                      in .clang-tidy; findings are reported, not fatal
                      (default: false)
    COVERAGE          build everything for gcov-style coverage; `run coverage`
                      runs the tests and writes the report (default: false)
    TOOLCHAIN         the C/C++ toolchain, e.g. msvc or clang-cl on Windows
                      (default: the first pcons finds)

Use a separate build directory for SANITIZE, CLANG_TIDY and COVERAGE, e.g.
`uvx pcons -B build/pcons/tidy CLANG_TIDY=1`.

Bundles are laid out exactly as the CMake build lays them out (same
target names, arch directory and Info.plist), so the two builds install
interchangeable plugin sets. Built bundles live in <build>/plugins/, which
can be used directly as an OFX_PLUGIN_PATH entry for testing.
"""

import os
import re
import shutil
import subprocess
import sys
from pathlib import Path
from string import Template

from pcons import Project, get_platform, get_var, get_variant, write_file
from pcons.contrib.bundle import create_macos_bundle
from pcons.packages.finders import ConanFinder
from pcons.toolchains.llvm import LlvmToolchain

# ---------------------------------------------------------------------------
# Options
# ---------------------------------------------------------------------------

VARIANT = get_variant("release")
BUILD_PLUGINS = get_var("BUILD_PLUGINS", False)
BUILD_UNIVERSAL = get_var("BUILD_UNIVERSAL", False)
MACOS_MIN = get_var("MACOS_MIN", "11.0")
BUILD_OPENCL = get_var("BUILD_OPENCL", False)
BUILD_CUDA = get_var("BUILD_CUDA", False)
PLUGIN_INSTALLDIR = get_var("PLUGIN_INSTALLDIR", "")
SANITIZE = get_var("SANITIZE", False)
CLANG_TIDY = get_var("CLANG_TIDY", False)
COVERAGE = get_var("COVERAGE", False)
TOOLCHAIN = get_var("TOOLCHAIN", "c")

platform = get_platform()

# These are the same names that the CMake build uses (cmake/OpenFX.cmake).
if platform.is_macos:
    ARCH_DIR = "MacOS"
    DEFAULT_INSTALLDIR = "/Library/OFX/Plugins/OpenFX Examples"
elif platform.is_windows:
    ARCH_DIR = "Win64"
    DEFAULT_INSTALLDIR = "C:/Program Files/Common Files/OFX/Plugins/OpenFX Examples"
else:
    ARCH_DIR = {"arm64": "Linux-aarch64", "i686": "Linux-x86"}.get(
        platform.arch, "Linux-x86-64"
    )
    DEFAULT_INSTALLDIR = "/usr/OFX/Plugins/OpenFX Examples"

# ---------------------------------------------------------------------------
# Project and environment
# ---------------------------------------------------------------------------

# The CLI defaults the build dir to build/, which CMake also uses, so by default
# the pcons tree goes in its own subdirectory, one per variant. An explicit
# `-B DIR` is used as given.
script_dir = Path(__file__).parent
build_dir = Path(os.environ.get("PCONS_BUILD_DIR", script_dir / "build"))
if build_dir.resolve() == (script_dir / "build").resolve():
    build_dir = build_dir / "pcons" / VARIANT
project = Project("openfx", build_dir=build_dir)
root = project.root_dir

env = project.Environment(toolchain=TOOLCHAIN)
env.set_variant(VARIANT)
env.cxx.set_standard("c++17")
env.cxx.defines.append("_HAS_AUTO_PTR_ETC")
env.cxx.defines.append("OFX_SUPPORTS_OPENGLRENDER")
if VARIANT == "debug":
    env.cxx.defines.append("DEBUG")
if SANITIZE:
    env.apply_preset("sanitize")
if CLANG_TIDY:
    env.use_clang_tidy()
if COVERAGE:
    env.apply_preset("coverage")
if platform.is_windows:
    env.cxx.flags.append("/EHsc")  # standard C++ exceptions, with unwinding
    env.cxx.defines.append("_CRT_SECURE_NO_WARNINGS")  # getenv, fopen, sscanf
else:
    env.cxx.flags.extend(
        ["-Wall", "-Wextra", "-Wno-deprecated", "-Wno-deprecated-declarations", "-fPIC"]
    )
if platform.is_linux:
    env.link.libs.extend(["dl", "pthread"])  # separate libraries before glibc 2.34
if platform.is_macos:
    # Target the oldest macOS that the binaries must run on, not the build
    # machine's version.
    min_macos = f"-mmacosx-version-min={MACOS_MIN}"
    env.cxx.flags.append(min_macos)
    env.link.flags.append(min_macos)
if platform.is_macos and BUILD_UNIVERSAL:
    env.cxx.flags.extend(["-arch", "x86_64", "-arch", "arm64"])
    env.link.flags.extend(["-arch", "x86_64", "-arch", "arm64"])

env.cxx.includes.extend(
    [
        root / "include",
        root / "Support" / "include",
        root / "HostSupport" / "include",
        root / "openfx-cpp" / "include",
    ]
)

# ---------------------------------------------------------------------------
# Conan dependencies (conanfile.py): expat for OfxHost and, with BUILD_PLUGINS,
# the packages that only the examples need (the conanfile's build_examples option).
# ---------------------------------------------------------------------------

conan = ConanFinder(
    conanfile=root / "conanfile.py", output_folder=project.build_dir / "conan"
)
# Keep Conan from adding this build's presets to the source tree's
# CMakeUserPresets.json, where they clash with the CMake build's own.
conan.set_profile_conf("tools.cmake.cmaketoolchain:user_presets", "")
if platform.is_macos:
    conan.set_profile_setting("os.version", MACOS_MIN)
profile = conan.sync_profile(env.toolchain, env=env, cppstd="17")
if BUILD_PLUGINS:
    # ConanFinder has no way to set options, so add an [options] section to the
    # profile instead.
    profile.write_text(profile.read_text() + "\n[options]\n&:build_examples=True\n")
conan.install()
project.add_package_finder(conan)

expat = project.find_package("expat")


def optional_package(name: str):
    return project.find_package(name, required=False)


# ---------------------------------------------------------------------------
# Libraries
# ---------------------------------------------------------------------------

ofxhost = project.StaticLibrary(
    "OfxHost", env, sources=sorted((root / "HostSupport" / "src").glob("*.cpp"))
)
ofxhost.public.include_dirs.extend([root / "include", root / "HostSupport" / "include"])
ofxhost.link(expat)

ofxsupport = project.StaticLibrary(
    "OfxSupport", env, sources=sorted((root / "Support" / "Library").glob("*.cpp"))
)
ofxsupport.public.include_dirs.extend([root / "include", root / "Support" / "include"])

# ---------------------------------------------------------------------------
# Test host (TestHost/), built as C++20 for std::span in the openfx-cpp headers.
# ---------------------------------------------------------------------------

host_env = env.clone()
host_env.cxx.set_standard("c++20")
host_env.cxx.includes.append(
    root / "TestHost" / "include"
)  # ofxtest/, shared with the test plugins
host_sources = sorted((root / "TestHost" / "src").glob("*.cpp"))
# Metal rendering (--gpu metal) on macOS; other platforms use MetalNone.cpp.
if platform.is_macos:
    host_sources.append(root / "TestHost" / "src" / "Metal.mm")
    host_env.cxx.flags.append("-fobjc-arc")
    host_env.Framework("Metal", "Foundation")
# The test host and its tests are built with hidden visibility, so that the
# host exports none of the bindings' symbols for a plugin to bind to.
testhost_env = host_env.clone()
if not platform.is_windows:
    testhost_env.cxx.flags.append("-fvisibility=hidden")
testhost = project.Program("ofxtesthost", testhost_env, sources=host_sources)


def git_commit() -> str:
    """Return the commit of the source tree, or "unknown" outside a git checkout."""
    result = subprocess.run(
        ["git", "rev-parse", "HEAD"],
        cwd=root,
        capture_output=True,
        text=True,
        check=False,
    )
    return result.stdout.strip() or "unknown"


def cuda_include_dir() -> Path | None:
    """Find the include directory of a CUDA 12 or later toolkit, from
    CUDA_PATH or the nvcc on PATH."""
    nvcc = shutil.which("nvcc")
    for home in (
        os.environ.get("CUDA_PATH"),
        nvcc and Path(nvcc).resolve().parent.parent,
    ):
        header = Path(home) / "include" / "cuda.h" if home else None
        if header and header.exists():
            version = re.search(r"#define\s+CUDA_VERSION\s+(\d+)", header.read_text())
            if version and int(version[1]) >= 12000:
                return header.parent
    return None


# CUDA rendering (--gpu cuda) needs the headers of CUDA 12 or later, and uses
# the driver loaded at run time. Without those headers, CudaNone.cpp is used.
cuda_include = None if platform.is_macos else cuda_include_dir()
if cuda_include:
    testhost.private.system_include_dirs.append(cuda_include)
    testhost.private.defines.append("OFX_TESTHOST_CUDA")

# ---------------------------------------------------------------------------
# A plugin's binary, for the plugins below and for the unit tests' test plugin.
# ---------------------------------------------------------------------------


def plugin_library(target: str, source_dir: Path, *, env, link=(), sources=None):
    """Build a plugin's binary, <target>.ofx, from the sources in source_dir."""
    plugin = project.SharedLibrary(
        target, env, sources=sources or sorted(source_dir.glob("*.cpp"))
    )
    plugin.output_prefix = ""
    plugin.output_suffix = ".ofx"
    # Export only the OFX entry points, as openfx_export_entry_points does in
    # cmake/OpenFX.cmake. OfxSetHost is optional, so it is a pattern, which a
    # linker doesn't require to match. On Windows, a DLL exports only what is
    # marked dllexport.
    if not platform.is_windows:
        plugin.set_option(
            "exported_symbols", ["OfxGetNumberOfPlugins", "OfxGetPlugin", "OfxSetHost*"]
        )
    for lib in link:
        plugin.link(lib)
    return plugin


# ---------------------------------------------------------------------------
# Unit tests for the openfx-cpp bindings (openfx-cpp/tests/). The plugin-side
# wrappers run against the host-side objects in the same process, so the tests
# need no plugin bundles and are built whenever the host is. There is one
# `pcons test` entry per source file; the test program takes the file name as
# a filter.
# ---------------------------------------------------------------------------

tests_dir = root / "openfx-cpp" / "tests"

# The plugins that the unit tests load, by the macro that gives a test the
# plugin's path. Like the test programs, they have default symbol visibility, and
# they export only the OFX entry points, so test_symbol_isolation.cpp checks that
# the export list alone keeps the bindings' symbols apart.
test_plugins = {
    macro: plugin_library(
        target,
        tests_dir / "plugins",
        env=env,
        sources=[tests_dir / "plugins" / source],
    )
    for macro, target, source in (
        (
            "OPENFX_TEST_TAKES_OVER_LOG",
            "openfx-cpp-test-takes-over-log",
            "takes_over_log.cpp",
        ),
        ("OPENFX_TEST_SET_HOST", "openfx-cpp-test-set-host", "set_host.cpp"),
    )
}


def unit_tests_env(base):
    """The environment of a unit test program: the tests' headers, and the paths
    of the plugins above."""
    e = base.clone()
    e.cxx.includes.append(tests_dir)
    for macro, plugin in test_plugins.items():
        path = (project.build_dir / f"{plugin.name}.ofx").resolve()
        e.cxx.defines.append(f'{macro}="{path.as_posix()}"')
    return e


tests_env = unit_tests_env(host_env)
cpptests = project.Program(
    "openfx-cpp-tests", tests_env, sources=sorted(tests_dir.glob("*.cpp"))
)
cpptests.depends(*test_plugins.values(), on_change=False)
for source in sorted(tests_dir.glob("test_*.cpp")):
    project.Test(
        f"openfx-cpp.{source.stem.removeprefix('test_')}",
        cpptests,
        args=[source.name],
        labels=["openfx-cpp"],
    )

# The same tests at C++17, the standard that the bindings promise. At C++17,
# ofxSpan.h uses tcb-span in place of std::span.
tests17_env = unit_tests_env(env)
tests17_env.cxx.set_standard("c++17")
cpptests17 = project.Program(
    "openfx-cpp-tests-cxx17", tests17_env, sources=sorted(tests_dir.glob("*.cpp"))
)
cpptests17.depends(*test_plugins.values(), on_change=False)
cpptests17.link(project.find_package("tcb-span"))
for source in sorted(tests_dir.glob("test_*.cpp")):
    project.Test(
        f"openfx-cpp.cxx17.{source.stem.removeprefix('test_')}",
        cpptests17,
        args=[source.name],
        labels=["openfx-cpp"],
    )

# Unit tests for the test host's own code (TestHost/tests/), as in the CMake
# build. The program links the host's sources other than main.cpp, and takes
# its main() and harness from the openfx-cpp tests. The tests build without
# CUDA: they need no GPU, and with TestHost/src on the include path, MSVC would
# find src/Cuda.h for <cuda.h>.
testhost_tests_dir = root / "TestHost" / "tests"
testhost_tests_env = testhost_env.clone()
testhost_tests_env.cxx.includes.extend([root / "TestHost" / "src", tests_dir])
testhost_tests = project.Program(
    "ofxtesthost-tests",
    testhost_tests_env,
    sources=[source for source in host_sources if source.name != "main.cpp"]
    + [tests_dir / "main.cpp"]
    + sorted(testhost_tests_dir.glob("test_*.cpp")),
)
for source in sorted(testhost_tests_dir.glob("test_*.cpp")):
    project.Test(
        f"testhost.{source.stem.removeprefix('test_')}",
        testhost_tests,
        args=[source.name],
        labels=["testhost"],
    )

# The header check, as in the CMake build. For each side (plugin and host), one
# translation unit includes every header of that side and the common headers.
# Those units and the minimal example plugin are each compiled at C++17 and
# C++20. A header that does not stand alone fails this build, rather than
# waiting for a consumer to find the problem. Nothing is linked.
cpp_include = root / "openfx-cpp" / "include"


def check_unit(side: str) -> Path:
    headers = [
        header
        for subdir in ("", side)
        for header in sorted((cpp_include / "openfx" / subdir).glob("*.h"))
    ]
    includes = "".join(
        f"#include <{h.relative_to(cpp_include).as_posix()}>\n" for h in headers
    )
    return write_file(
        project.build_dir / "check" / f"check-{side}.cpp",
        "// Generated by pcons-build.py. Do not edit.\n" + includes,
    )


check_sources = [
    check_unit("plugin"),
    check_unit("host"),
    root / "openfx-cpp" / "examples" / "minimal-plugin" / "minimal.cpp",
]
for standard in ("17", "20"):
    check_env = env.clone()
    check_env.cxx.set_standard(f"c++{standard}")
    check = project.StaticLibrary(
        f"openfx-cpp-check-cxx{standard}", check_env, sources=check_sources
    )
    if standard == "17":
        check.link(project.find_package("tcb-span"))

# ---------------------------------------------------------------------------
# Plugins
# ---------------------------------------------------------------------------

PLIST_TEMPLATE = root / "Examples" / "Info.plist.in"
project.add_configure_dependency(PLIST_TEMPLATE)


def plugin_plist(target: str):
    """Write the Info.plist of the bundle for the plugin binary <target>.ofx."""
    return write_file(
        project.build_dir / "plists" / target / "Info.plist",
        Template(PLIST_TEMPLATE.read_text()).substitute(
            PLUGIN_NAME=target,
            PLUGIN_EXE=f"{target}.ofx",
            BUNDLE_IDENTIFIER=f"org.openeffects.plugins.{target}",
            BUNDLE_SIGNATURE="????",
            PLUGIN_VERSION="1.0.0",
        ),
    )


def ofx_plugin(target: str, source_dir: Path, *, env, link=(), sources=None):
    """Build one plugin as <build>/plugins/<target>.ofx.bundle.

    Returns (plugin, bundle, plist). The bundle target represents the whole
    bundle, and the system install reuses the plist."""
    plugin = plugin_library(target, source_dir, env=env, link=link, sources=sources)
    plist = plugin_plist(target)
    bundle = create_macos_bundle(
        project,
        env,
        plugin,
        bundle_dir=Path("plugins") / f"{target}.ofx.bundle",
        info_plist=plist,
        arch_subdir=ARCH_DIR,
    )
    bundle.build_tier = "default"
    return plugin, bundle, plist


def plugin_env(base, *, opengl=False, opencl=False):
    e = base.clone()
    if not platform.is_windows:
        e.cxx.flags.append("-fvisibility=hidden")
    if opengl:
        if platform.is_macos:
            e.Framework("OpenGL")
        else:
            e.link.libs.append("opengl32" if platform.is_windows else "GL")
    if opencl:
        if platform.is_macos:
            e.Framework("OpenCL")
        else:
            e.link.libs.append("OpenCL")
    return e


plugins = []

if BUILD_PLUGINS:
    examples_dir = root / "Examples"
    support_dir = root / "Support"
    plugins_dir = support_dir / "Plugins"

    ex_env = plugin_env(env)
    ex_env.cxx.includes.append(examples_dir / "include")
    ex_gl_env = plugin_env(env, opengl=True)
    ex_gl_env.cxx.includes.append(examples_dir / "include")

    # Examples: the same list as Examples/CMakeLists.txt.
    for name in [
        "Basic",
        "ChoiceParams",
        "DepthConverter",
        "DrawSuite",
        "Invert",
        "Rectangle",
        "Test",
    ]:
        plugins.append(ofx_plugin(f"example-{name}", examples_dir / name, env=ex_env))
    for name in ["Custom", "OpenGL"]:
        plugins.append(
            ofx_plugin(f"example-{name}", examples_dir / name, env=ex_gl_env)
        )

    # TestProps: a property-compliance test plugin built on openfx-cpp (C++20
    # for std::span). It also compiles the host-specific-props example header,
    # and reads the test configuration through TestHost/include/ofxtest.
    tp_env = plugin_env(env)
    tp_env.cxx.set_standard("c++20")
    tp_env.cxx.includes.append(root / "openfx-cpp" / "examples" / "host-specific-props")
    tp_env.cxx.includes.append(root / "TestHost" / "include")
    plugins.append(
        ofx_plugin("example-TestProps", examples_dir / "TestProps", env=tp_env)
    )
    test_props = plugins[-1]

    # CppGain: a gain/offset filter written entirely on the openfx-cpp plugin
    # bindings (C++20 for std::span, like TestProps).
    cg_env = plugin_env(env)
    cg_env.cxx.set_standard("c++20")
    cg_dir = examples_dir / "CppGain"
    cg_sources = sorted(cg_dir.glob("*.cpp"))
    if platform.is_macos:
        # CppGain's Metal render.
        cg_sources.append(cg_dir / "metal.mm")
        cg_env.cxx.flags.append("-fobjc-arc")
        cg_env.Framework("Metal", "Foundation")
    plugins.append(
        ofx_plugin("example-CppGain", cg_dir, env=cg_env, sources=cg_sources)
    )

    cimg, spdlog = optional_package("CImg"), optional_package("spdlog")
    have_colourspace = bool(cimg and spdlog)
    if cimg and spdlog:
        cs_env = ex_env.clone()
        if platform.is_windows:
            cs_env.link.libs.append("shell32")  # CImg's SHGetSpecialFolderPathA
        plugins.append(
            ofx_plugin(
                "example-ColourSpace",
                examples_dir / "ColourSpace",
                env=cs_env,
                link=[cimg, spdlog],
            )
        )
    else:
        print("Skipping example-ColourSpace: CImg and spdlog not available from Conan")

    # Support plugins: the same list as Support/Plugins/CMakeLists.txt.
    sp_env = plugin_env(env, opengl=True)
    sp_env.cxx.includes.append(plugins_dir / "include")
    for name in [
        "Basic",
        "ChoiceParams",
        "Field",
        "Generator",
        "Invert",
        "MultiBundle",
        "Retimer",
        "Tester",
        "Transition",
    ]:
        plugins.append(
            ofx_plugin(
                f"example-{name}-support",
                plugins_dir / name,
                env=sp_env,
                link=[ofxsupport],
            )
        )

    # GPUGain: Metal on macOS, with OpenCL and CUDA as options.
    gpu_dir = plugins_dir / "GPUGain"
    gpu_env = plugin_env(env, opengl=True, opencl=BUILD_OPENCL)
    gpu_env.cxx.includes.append(plugins_dir / "include")
    gpu_sources = sorted(gpu_dir.glob("*.cpp"))
    if BUILD_OPENCL:
        gpu_env.cxx.defines.append("OFX_SUPPORTS_OPENCLRENDER")
    else:
        gpu_sources = [s for s in gpu_sources if "OpenCLKernel" not in s.name]
    if platform.is_macos:
        gpu_sources += sorted(gpu_dir.glob("*.mm"))
        for fw in ["Metal", "Foundation", "QuartzCore"]:
            gpu_env.Framework(fw)
    elif BUILD_CUDA:
        gpu_env.add_toolchain("cuda")
        gpu_env.cxx.defines.append("OFX_SUPPORTS_CUDARENDER")
        gpu_sources += sorted(gpu_dir.glob("*.cu"))
    plugins.append(
        ofx_plugin(
            "example-GPUGain-support",
            gpu_dir,
            env=gpu_env,
            link=[ofxsupport],
            sources=gpu_sources,
        )
    )

    plugins.append(
        ofx_plugin(
            "example-PropTester",
            support_dir / "PropTester",
            env=sp_env,
            link=[ofxsupport],
        )
    )

    # The openfx-cpp example plugins: one bundle for each directory with sources,
    # called example-<directory>-cpp. gpu-gain gets Metal on macOS, and OpenCL and
    # CUDA if they are enabled.
    for example_dir in sorted((root / "openfx-cpp" / "examples").glob("*/")):
        example_sources = sorted(example_dir.glob("*.cpp"))
        if not example_sources:
            continue
        gpu = example_dir.name == "gpu-gain"
        example_env = plugin_env(
            env,
            opengl=example_dir.name == "param-types",
            opencl=gpu and BUILD_OPENCL,
        )
        example_env.cxx.set_standard("c++20")
        if gpu and BUILD_OPENCL:
            example_env.cxx.defines.append("OFX_SUPPORTS_OPENCLRENDER")
        if gpu and BUILD_CUDA and not platform.is_macos:
            example_env.add_toolchain("cuda")
            example_env.cxx.defines.append("OFX_SUPPORTS_CUDARENDER")
            example_sources += sorted(example_dir.glob("*.cu"))
        mm = sorted(example_dir.glob("*.mm")) if platform.is_macos else []
        if mm:
            example_sources += mm
            example_env.cxx.flags.append("-fobjc-arc")
            example_env.Framework("Metal", "Foundation", "QuartzCore")
        plugins.append(
            ofx_plugin(
                f"example-{example_dir.name}-cpp",
                example_dir,
                env=example_env,
                sources=example_sources,
            )
        )

    # Tests: the test host driving the plugins just built (`pcons test`).
    # Tests run in the build directory, so the bundle paths are relative to it.
    bundle_dir = Path("plugins")

    def host_test(name, *args, should_fail=False):
        project.Test(
            f"host.{name}",
            testhost,
            args=[str(a) for a in args],
            labels=["host"],
            should_fail=should_fail,
        )

    def bundle(target):
        return bundle_dir / f"{target}.ofx.bundle"

    host_test("list", bundle_dir, "--list")
    host_test(
        "invert",
        bundle("example-Invert"),
        "--fill",
        "0.25,0.5,0.75,1",
        "--expect",
        "3,3,0.75,0.5,0.25,0",
    )
    host_test(
        "gain-param",
        bundle("example-Basic"),
        "--param",
        "scale=2",
        "--fill",
        "0.25,0.25,0.25,1",
        "--expect",
        "5,5,0.5,0.5,0.5,2",
    )
    # The host's checks fail a run whose result is wrong: a pixel of another
    # value, a pixel outside the output, a parameter of another value or one
    # that does not exist, or too few draw commands. --expect-draws >=N
    # accepts N.
    host_test(
        "expect-catches-a-wrong-pixel",
        bundle("example-Invert"),
        "--fill",
        "0.25,0.5,0.75,1",
        "--expect",
        "3,3,0.25,0.5,0.75,1",
        should_fail=True,
    )
    host_test(
        "expect-catches-a-pixel-outside-the-output",
        bundle("example-Invert"),
        "--fill",
        "0.25,0.5,0.75,1",
        "--size",
        "8x8",
        "--expect",
        "8,3,0.75,0.5,0.25,0",
        should_fail=True,
    )
    host_test(
        "expect-param-catches-a-wrong-value",
        bundle("example-Basic"),
        "--param",
        "scale=2",
        "--fill",
        "0.25,0.25,0.25,1",
        "--expect-param",
        "scale=3",
        should_fail=True,
    )
    host_test(
        "expect-param-catches-an-unknown-param",
        bundle("example-Basic"),
        "--fill",
        "0.25,0.25,0.25,1",
        "--expect-param",
        "nosuch=1",
        should_fail=True,
    )
    host_test(
        "expect-draws-at-least",
        bundle("example-CppGain"),
        "--size",
        "32x32",
        "--interact",
        "--draw",
        "--expect-draws",
        ">=3",
    )
    host_test(
        "expect-draws-catches-too-few",
        bundle("example-CppGain"),
        "--size",
        "32x32",
        "--interact",
        "--draw",
        "--expect-draws",
        ">3",
        should_fail=True,
    )
    host_test(
        "support-invert",
        bundle("example-Invert-support"),
        "--fill",
        "0.25,0.5,0.75,1",
        "--expect",
        "3,3,0.75,0.5,0.25,0",
    )
    host_test(
        "chain",
        bundle_dir,
        "--plugin",
        "net.sf.openfx.basicPlugin",
        "--param",
        "scale=2",
        "--plugin",
        "net.sf.openfx.invertPlugin",
        "--fill",
        "0.25,0.25,0.25,1",
        "--expect",
        "10,10,0.5,0.5,0.5,0",
    )
    host_test(
        "chain-roundtrip",
        bundle_dir,
        "--plugin",
        "uk.co.thefoundry.OfxInvertExample",
        "--plugin",
        "uk.co.thefoundry.OfxInvertExample",
        "--fill",
        "0.25,0.5,0.75,1",
        "--expect",
        "3,3,0.25,0.5,0.75,1",
    )
    host_test(
        "generator",
        bundle("example-Rectangle"),
        "--context",
        "OfxImageEffectContextGenerator",
        "--param",
        "colour=1,0,0,1",
        "--size",
        "32x32",
        "--expect",
        "16,16,1,0,0,1",
    )
    host_test(
        "generator-infinite-rod", bundle("example-Generator-support"), "--size", "32x32"
    )
    # A host may offer no components on a generator's output, as some hosts do.
    # The noise generator asks for RGBA, while the Rectangle example leaves the
    # output with no components.
    host_test(
        "generator-output-components",
        bundle("example-Generator-support"),
        "--context",
        "OfxImageEffectContextGenerator",
        "--output-components",
        "none",
        "--size",
        "16x16",
    )
    host_test(
        "generator-keeps-no-components",
        bundle("example-Rectangle"),
        "--context",
        "OfxImageEffectContextGenerator",
        "--output-components",
        "none",
        "--size",
        "16x16",
        should_fail=True,
    )
    host_test(
        "rectangle-over-input",
        bundle("example-Rectangle"),
        "--param",
        "colour=0,1,0,1",
        "--param",
        "corner1=8,8",
        "--param",
        "corner2=24,24",
        "--size",
        "32x32",
        "--expect",
        "16,16,0,1,0,1",
        "--expect",
        "2,2,0.0645,0.0645,0.5,1",
    )
    host_test(
        "choice-params",
        bundle("example-ChoiceParams-support"),
        "--param",
        "red_choice=1",
        "--param",
        "green_choice=1",
        "--param",
        "blue_choice=blue_0.5",
        "--fill",
        "0.5,0.5,0.5,1",
        "--expect",
        "4,4,0.25,0.5,0.25,1",
    )
    host_test(
        "strchoice-unknown-uses-default",
        bundle("example-ChoiceParams-support"),
        "--param",
        "blue_choice=not-an-option",
        "--fill",
        "0.5,0.5,0.5,1",
        "--expect",
        "4,4,0,0,0,1",
    )
    host_test(
        "clip-prefs-identity",
        bundle("example-DepthConverter"),
        "--param",
        "depth=2",
        "--fill",
        "0.25,0.5,0.75,1",
        "--expect",
        "4,4,0.25,0.5,0.75,1",
    )
    host_test(
        "many-param-types",
        bundle("example-Tester-support"),
        "--describe",
        "--fill",
        "0.5,0.5,0.5,1",
    )
    host_test(
        "dump-props",
        bundle("example-Tester-support"),
        "--dump-props",
        "--fill",
        "0.5,0.5,0.5,1",
    )
    # Press a push button, as a user would by clicking it. Only a push button
    # can be pressed.
    host_test(
        "press-button",
        bundle("example-Tester-support"),
        "--press",
        "pbButton",
        "--fill",
        "0.5,0.5,0.5,1",
    )
    host_test(
        "press-not-a-button",
        bundle("example-Tester-support"),
        "--press",
        "angleTest",
        "--fill",
        "0.5,0.5,0.5,1",
        should_fail=True,
    )
    host_test(
        "props-compliance",
        bundle("example-TestProps"),
        "--param",
        "scale=2",
        "--fill",
        "0.5,0.5,0.5,1",
    )
    # A host that lacks some suites or properties. TestProps logs what is missing
    # and continues. Without the image effect suite it can't check anything, so
    # Load fails.
    host_test(
        "props-without-optional-suites",
        bundle("example-TestProps"),
        "--without-suite",
        "OfxMemorySuite",
        "--without-suite",
        "OfxMultiThreadSuite",
        "--without-suite",
        "OfxMessageSuite",
        "--param",
        "scale=2",
        "--fill",
        "0.5,0.5,0.5,1",
    )
    host_test(
        "props-without-param-suite",
        bundle("example-TestProps"),
        "--without-suite",
        "OfxParameterSuite",
        "--fill",
        "0.5,0.5,0.5,1",
    )
    host_test(
        "props-failing-reads",
        bundle("example-TestProps"),
        "--fail-property",
        "OfxPropVersionLabel",
        "--fail-property",
        "OfxParamPropDoubleType",
        "--param",
        "scale=2",
        "--fill",
        "0.5,0.5,0.5,1",
    )
    host_test(
        "props-needs-effect-suite",
        bundle("example-TestProps"),
        "--without-suite",
        "OfxImageEffectSuite",
        "--fill",
        "0.5,0.5,0.5,1",
        should_fail=True,
    )
    # With no input in the general context, the default region of definition
    # is the project window, which here doesn't start at the origin.
    host_test(
        "props-no-input",
        bundle("example-TestProps"),
        "--context",
        "OfxImageEffectContextGeneral",
        "--no-input",
        "--origin",
        "10,20",
        "--size",
        "100x50",
        "--expect",
        "50,25,0,0,0,0",
    )
    # A position default given in normalised coordinates lands in the middle of
    # the project, wherever the project is.
    host_test(
        "normalised-default-position",
        bundle("example-TestProps"),
        "--origin",
        "10,20",
        "--size",
        "100x50",
        "--expect-param",
        "xyAbsolute=60,45",
        "--expect-param",
        "xy=50,25",
    )
    if platform.is_macos:
        # GPUGain's Metal path, given Metal buffers and the host's queue. The
        # result should match the CPU render, and is read back once the queue
        # has finished.
        host_test(
            "gpugain-metal",
            bundle("example-GPUGain-support"),
            "--gpu",
            "metal",
            "--param",
            "scaleR=2",
            "--fill",
            "0.5,0.25,1,1",
            "--size",
            "32x16",
            "--expect",
            "4,4,1,0.25,1,1",
            "--expect",
            "30,14,1,0.25,1,1",
        )
    elif BUILD_CUDA and cuda_include:
        # GPUGain's CUDA path, using the CUDA runtime. The host gives the plugin
        # device memory and a stream from the primary context, which the
        # runtime also uses.
        host_test(
            "gpugain-cuda",
            bundle("example-GPUGain-support"),
            "--gpu",
            "cuda",
            "--param",
            "scaleR=2",
            "--fill",
            "0.5,0.25,1,1",
            "--size",
            "32x16",
            "--expect",
            "4,4,1,0.25,1,1",
            "--expect",
            "30,14,1,0.25,1,1",
        )
    # TestProps tests its string parameter, then restores the parameter's
    # original value.
    host_test(
        "props-keeps-param-values",
        bundle("example-TestProps"),
        "--param",
        "caption=mine",
        "--expect-param",
        "caption=mine",
        "--fill",
        "0.5,0.5,0.5,1",
        "--expect",
        "3,3,0.5,0.5,0.5,1",
    )
    # String lifetimes (OpenFX issue #273). TestProps holds no string longer
    # than the strictest rule allows. Its audit of the host's strings passes
    # when the host follows the rule that the audit checks, and catches a host
    # that is stricter than that rule.
    string_audit = root / "TestHost" / "config" / "string-audit.toml"
    host_test(
        "strings-next-call",
        bundle("example-TestProps"),
        "--string-lifetime",
        "next-call",
        "--param",
        "scale=2",
        "--fill",
        "0.5,0.5,0.5,1",
    )
    host_test(
        "strings-audit",
        bundle("example-TestProps"),
        "--config",
        string_audit,
        "--string-lifetime",
        "same-value",
        "--param",
        "scale=2",
        "--fill",
        "0.5,0.5,0.5,1",
    )
    host_test(
        "strings-audit-catches-early-expiry",
        bundle("example-TestProps"),
        "--config",
        string_audit,
        "--string-lifetime",
        "next-call",
        "--param",
        "scale=2",
        "--fill",
        "0.5,0.5,0.5,1",
        should_fail=True,
    )
    host_test(
        "cppgain",
        bundle("example-CppGain"),
        "--param",
        "gain=2,2,2,1",
        "--fill",
        "0.25,0.25,0.25,1",
        "--expect",
        "5,5,0.5,0.5,0.5,1",
    )
    host_test(
        "cppgain-level",
        bundle("example-CppGain"),
        "--param",
        "perChannel=false",
        "--param",
        "level=2",
        "--fill",
        "0.25,0.25,0.25,0.5",
        "--expect",
        "5,5,0.5,0.5,0.5,0.5",
    )
    host_test(
        "cppgain-byte-rgb",
        bundle("example-CppGain"),
        "--depth",
        "Byte",
        "--components",
        "RGB",
        "--param",
        "gain=2,2,2,1",
        "--param",
        "offset=0.25",
        "--fill",
        "0.25,0.25,0.25,1",
        "--expect",
        "5,5,0.7529,0.7529,0.7529,1",
    )
    if platform.is_macos:
        # On Metal, rendered in tiles so that the kernel must work within the
        # render window. CppGain leaves byte images, and rows that aren't a
        # whole number of pixels, to the host, which retries them on the CPU.
        host_test(
            "cppgain-metal",
            bundle("example-CppGain"),
            "--gpu",
            "metal",
            "--tiles",
            "3",
            "--check-tiles",
            "--param",
            "gain=2,2,2,1",
            "--param",
            "offset=0.25",
            "--fill",
            "0.25,0.25,0.25,1",
            "--expect",
            "5,5,0.75,0.75,0.75,1",
        )
        host_test(
            "cppgain-metal-byte",
            bundle("example-CppGain"),
            "--gpu",
            "metal",
            "--depth",
            "Byte",
            "--param",
            "gain=2,2,2,1",
            "--param",
            "offset=0.25",
            "--fill",
            "0.25,0.25,0.25,1",
            "--expect",
            "5,5,0.7529,0.7529,0.7529,1",
        )
        host_test(
            "cppgain-metal-row-padding",
            bundle("example-CppGain"),
            "--gpu",
            "metal",
            "--row-padding",
            "3",
            "--param",
            "gain=2,2,2,1",
            "--param",
            "offset=0.25",
            "--fill",
            "0.25,0.25,0.25,1",
            "--expect",
            "5,5,0.75,0.75,0.75,1",
        )
    # With no input connected, CppGain asks for RGBA output when the host
    # offers no components.
    host_test(
        "cppgain-no-input",
        bundle("example-CppGain"),
        "--context",
        "OfxImageEffectContextGeneral",
        "--no-input",
        "--output-components",
        "none",
        "--param",
        "offset=0.25",
        "--size",
        "8x8",
        "--expect",
        "4,4,0.25,0.25,0.25,0",
    )
    # CppGain's source is attached only after the host first asks for clip
    # preferences, so the host's next request must replace the plugin's first,
    # default reply.
    host_test(
        "cppgain-attach-in-steps",
        bundle("example-CppGain"),
        "--context",
        "OfxImageEffectContextGeneral",
        "--attach-in-steps",
        "--components",
        "RGB",
        "--param",
        "gain=2,2,2,1",
        "--fill",
        "0.25,0.25,0.25,1",
        "--expect",
        "5,5,0.5,0.5,0.5,1",
    )
    host_test(
        "mask-clip",
        bundle("example-Basic-support"),
        "--context",
        "OfxImageEffectContextGeneral",
        "--param",
        "scale=2",
        "--clip",
        "Mask=fill:0,0,0,0.5",
        "--fill",
        "0.25,0.25,0.25,1",
        "--expect",
        "5,5,0.375,0.375,0.375,1",
    )

    # The actions that the host calls about a frame before rendering the frame,
    # and the actions that bracket an edit. The Support library handles RoI and
    # FramesNeeded in its base class, so these plugins exercise both sides.
    host_test(
        "roi-frames-needed",
        bundle("example-Basic-support"),
        "--context",
        "OfxImageEffectContextGeneral",
        "--param",
        "scale=2",
        "--verbose",
        "--fill",
        "0.25,0.25,0.25,1",
        "--expect",
        "5,5,0.5,0.5,0.5,1",
    )
    host_test(
        "roi-frames-needed-filter",
        bundle("example-Invert-support"),
        "--verbose",
        "--fill",
        "0.25,0.5,0.75,1",
        "--expect",
        "3,3,0.75,0.5,0.25,0",
    )
    host_test(
        "time-domain",
        bundle("example-Basic"),
        "--context",
        "OfxImageEffectContextGeneral",
        "--size",
        "32x32",
        "--verbose",
    )

    # Colour management (OFX 1.5). CppGain declares the basic style and handles
    # GetOutputColourspace; colour management otherwise doesn't affect the gain.
    host_test(
        "cppgain-colour-basic",
        bundle("example-CppGain"),
        "--colour-management",
        "basic",
        "--verbose",
        "--param",
        "gain=2,2,2,1",
        "--fill",
        "0.25,0.25,0.25,1",
        "--expect",
        "5,5,0.5,0.5,0.5,1",
    )
    # A basic-style plugin under a core-style host. The negotiation falls back to
    # basic, so the host gives the basic colourspace that stands for ACEScct.
    host_test(
        "cppgain-colour-core-host",
        bundle("example-CppGain"),
        "--colour-management",
        "core",
        "--colourspace",
        "ACEScct",
        "--verbose",
        "--param",
        "gain=2,2,2,1",
        "--fill",
        "0.25,0.25,0.25,1",
        "--expect",
        "5,5,0.5,0.5,0.5,1",
    )
    # CppGain reads the clip's preferred colourspaces, a list of strings, while
    # each string the host returns expires at the host's next call.
    host_test(
        "cppgain-colour-next-call",
        bundle("example-CppGain"),
        "--colour-management",
        "basic",
        "--colourspace",
        "ofx_display_sdr",
        "--string-lifetime",
        "next-call",
        "--param",
        "gain=2,2,2,1",
        "--fill",
        "0.25,0.25,0.25,1",
        "--expect",
        "5,5,0.5,0.5,0.5,1",
    )
    # A host may hold a clip's colourspace with no value until its input is
    # connected, and the output's until the plugin chooses it.
    host_test(
        "cppgain-colour-on-connect",
        bundle("example-CppGain"),
        "--colour-management",
        "basic",
        "--colourspace-on-connect",
        "--verbose",
        "--param",
        "gain=2,2,2,1",
        "--fill",
        "0.25,0.25,0.25,1",
        "--expect",
        "5,5,0.5,0.5,0.5,1",
    )
    if have_colourspace:
        # The ColourSpace examples copy the source and draw a label on the copy.
        # The label starts at x=100, so a narrower frame is a plain copy.
        for style, plugin in [("basic", "Basic"), ("core", "Core"), ("core", "Full")]:
            host_test(
                f"colour-{style}-{plugin.lower()}",
                bundle("example-ColourSpace"),
                "--plugin",
                f"io.aswf.openfx.example.ColourspacePlugin{plugin}",
                "--colour-management",
                style,
                "--verbose",
                "--size",
                "64x200",
                "--fill",
                "0.25,0.5,0.75,1",
                "--expect",
                "5,5,0.25,0.5,0.75,1",
            )
        # A core-style plugin under a basic-style host falls back to basic.
        host_test(
            "colour-core-plugin-basic-host",
            bundle("example-ColourSpace"),
            "--plugin",
            "io.aswf.openfx.example.ColourspacePluginCore",
            "--colour-management",
            "basic",
            "--verbose",
            "--size",
            "64x200",
            "--fill",
            "0.25,0.5,0.75,1",
            "--expect",
            "5,5,0.25,0.5,0.75,1",
        )
        host_test(
            "colour-core-on-connect",
            bundle("example-ColourSpace"),
            "--plugin",
            "io.aswf.openfx.example.ColourspacePluginCore",
            "--colour-management",
            "core",
            "--colourspace-on-connect",
            "--verbose",
            "--size",
            "64x200",
            "--fill",
            "0.25,0.5,0.75,1",
            "--expect",
            "5,5,0.25,0.5,0.75,1",
        )
        # The host gives the input colourspace, and the plugin replies with an
        # output colourspace of its own choice, which must still be a
        # colourspace that the core style offers.
        host_test(
            "colour-core-colourspace",
            bundle("example-ColourSpace"),
            "--plugin",
            "io.aswf.openfx.example.ColourspacePluginCore",
            "--colour-management",
            "core",
            "--colourspace",
            "ACEScct",
            "--verbose",
            "--param",
            "output_colourspace=ACEScg",
            "--size",
            "64x200",
            "--fill",
            "0.25,0.5,0.75,1",
            "--expect",
            "5,5,0.25,0.5,0.75,1",
        )

    # Tiles: several Render actions per frame, each seeing only its own window.
    # --check-tiles also renders the whole frame at once, and fails if the
    # tiled and whole renders differ.
    host_test(
        "tiles-gain",
        bundle("example-Basic"),
        "--tiles",
        "3",
        "--check-tiles",
        "--param",
        "scale=2",
        "--fill",
        "0.25,0.25,0.25,1",
        "--expect",
        "5,5,0.5,0.5,0.5,2",
    )
    host_test(
        "tiles-invert",
        bundle("example-Invert-support"),
        "--tiles",
        "3",
        "--check-tiles",
        "--fill",
        "0.25,0.5,0.75,1",
        "--expect",
        "3,3,0.75,0.5,0.25,0",
    )
    host_test(
        "tiles-fixed-size",
        bundle("example-Rectangle"),
        "--tile",
        "7x5",
        "--check-tiles",
        "--param",
        "colour=0,1,0,1",
        "--param",
        "corner1=8,8",
        "--param",
        "corner2=24,24",
        "--size",
        "32x32",
        "--expect",
        "16,16,0,1,0,1",
        "--expect",
        "2,2,0.0645,0.0645,0.5,1",
    )
    # Render scale: the rectangle's canonical corners land at half the pixel coordinates.
    host_test(
        "render-scale-generator",
        bundle("example-Rectangle"),
        "--context",
        "generator",
        "--render-scale",
        "0.5",
        "--param",
        "colour=1,0,0,1",
        "--param",
        "corner1=8,8",
        "--param",
        "corner2=24,24",
        "--size",
        "32x32",
        "--expect",
        "4,4,1,0,0,1",
        "--expect",
        "6,6,1,0,0,1",
    )
    host_test(
        "render-scale-filter",
        bundle("example-Rectangle"),
        "--render-scale",
        "0.5",
        "--param",
        "colour=0,1,0,1",
        "--param",
        "corner1=8,8",
        "--param",
        "corner2=24,24",
        "--size",
        "32x32",
        "--fill",
        "0.25,0.25,0.25,1",
        "--expect",
        "6,6,0,1,0,1",
        "--expect",
        "1,1,0.25,0.25,0.25,1",
    )
    host_test(
        "render-scale-tiled",
        bundle("example-Rectangle"),
        "--render-scale",
        "0.5",
        "--tiles",
        "3",
        "--check-tiles",
        "--param",
        "colour=0,1,0,1",
        "--param",
        "corner1=8,8",
        "--param",
        "corner2=24,24",
        "--size",
        "32x32",
        "--fill",
        "0.25,0.25,0.25,1",
        "--expect",
        "6,6,0,1,0,1",
    )
    # In a chain, each plugin gets the previous plugin's output at the same
    # render scale, so the 64x64 frame is 32x32 at every stage.
    host_test(
        "render-scale-chain",
        bundle("example-CppGain"),
        "--render-scale",
        "0.5",
        "--plugin",
        "org.openeffects.cpp.gain",
        "--param",
        "gain=2,2,2,1",
        "--plugin",
        "org.openeffects.cpp.gain",
        "--param",
        "gain=2,2,2,1",
        "--fill",
        "0.25,0.25,0.25,1",
        "--expect",
        "20,20,1,1,1,1",
    )

    # Animation: a keyed double interpolates between its keys, so each frame differs.
    host_test(
        "animated-param",
        bundle("example-Basic"),
        "--param",
        "scale@0=1",
        "--param",
        "scale@4=3",
        "--frames",
        "0-4",
        "--fill",
        "0.25,0.25,0.25,1",
        "--expect",
        "0:5,5,0.25,0.25,0.25,1",
        "--expect",
        "4:5,5,0.75,0.75,0.75,3",
    )
    host_test(
        "sequence",
        bundle("example-Basic-support"),
        "--frames",
        "0-2",
        "--param",
        "scale@0=1",
        "--param",
        "scale@2=3",
        "--fill",
        "0.25,0.25,0.25,1",
        "--expect",
        "0:4,4,0.25,0.25,0.25,1",
        "--expect",
        "1:4,4,0.5,0.5,0.5,1",
        "--expect",
        "2:4,4,0.75,0.75,0.75,1",
    )
    # A parameter type that does not animate takes the keyframe as its value.
    host_test(
        "no-animation-ignores-key",
        bundle("example-ChoiceParams-support"),
        "--param",
        "red_choice@2=1",
        "--frames",
        "0-2",
        "--fill",
        "0.5,0.5,0.5,1",
        "--expect",
        "0:4,4,0.25,0,0,1",
        "--expect",
        "2:4,4,0.25,0,0,1",
    )
    # The multithread suite. The other tests run on its thread pool; these
    # run threaded plugins with new threads for each call too. CppGain splits
    # a frame into bands only at this size.
    for threads in ("pool", "spawn"):
        host_test(
            f"threads-{threads}-cppgain",
            bundle("example-CppGain"),
            "--threads",
            threads,
            "--size",
            "256x256",
            "--param",
            "gain=2,2,2,1",
            "--fill",
            "0.25,0.25,0.25,1",
            "--expect",
            "5,5,0.5,0.5,0.5,1",
            "--expect",
            "250,250,0.5,0.5,0.5,1",
        )
    host_test(
        "threads-spawn-basic",
        bundle("example-Basic"),
        "--threads",
        "spawn",
        "--param",
        "scale=2",
        "--fill",
        "0.25,0.25,0.25,1",
        "--expect",
        "5,5,0.5,0.5,0.5,2",
    )
    host_test(
        "threads-spawn-support-sequence",
        bundle("example-Basic-support"),
        "--threads",
        "spawn",
        "--frames",
        "0-2",
        "--param",
        "scale@0=1",
        "--param",
        "scale@2=3",
        "--fill",
        "0.25,0.25,0.25,1",
        "--expect",
        "0:4,4,0.25,0.25,0.25,1",
        "--expect",
        "2:4,4,0.75,0.75,0.75,1",
    )
    # Overlay interacts (OFX 1.5 Draw suite). The DrawSuite example draws a
    # crosshair for its "point" parameter and drags it with the pen; CppGain's
    # overlay is the same idea written with the openfx-cpp plugin bindings.
    host_test(
        "interact-draw",
        bundle("example-DrawSuite"),
        "--size",
        "64x64",
        "--interact",
        "--draw",
        "--expect-draws",
        ">0",
    )
    host_test(
        "interact-pen-drag",
        bundle("example-DrawSuite"),
        "--size",
        "64x64",
        "--interact",
        "--pen",
        "down",
        "32,32",
        "--pen",
        "move",
        "40,44",
        "--pen",
        "up",
        "40,44",
        "--draw",
        "--expect-draws",
        ">0",
        "--expect-param",
        "point=40,44",
    )
    host_test(
        "interact-keys-focus",
        bundle("example-DrawSuite"),
        "--size",
        "32x32",
        "--interact",
        "--focus",
        "in",
        "--key",
        "down",
        "Escape",
        "--key",
        "up",
        "Escape",
        "--focus",
        "out",
        "--draw",
        "--expect-draws",
        ">0",
    )
    host_test(
        "interact-cppgain",
        bundle("example-CppGain"),
        "--size",
        "32x32",
        "--interact",
        "--pen",
        "down",
        "16,16",
        "--pen",
        "move",
        "20,24",
        "--pen",
        "up",
        "20,24",
        "--draw",
        "--expect-draws",
        "3",
        "--expect-param",
        "centre=20,24",
        "--param",
        "gain=2,2,2,1",
        "--fill",
        "0.25,0.25,0.25,1",
        "--expect",
        "5,5,0.5,0.5,0.5,1",
    )
    # A change to a slaved parameter makes the host redraw the overlay.
    host_test(
        "interact-slaved-param",
        bundle("example-CppGain"),
        "--size",
        "32x32",
        "--interact",
        "--param",
        "centre=8,8",
        "--expect-draws",
        "3",
    )

    # The openfx-cpp example plugins.
    host_test(
        "cpp-minimal-plugin",
        bundle("example-minimal-plugin-cpp"),
        "--param",
        "brightness=2",
        "--fill",
        "0.25,0.25,0.25,1",
        "--expect",
        "3,3,0.5,0.5,0.5,1",
    )
    host_test(
        "cpp-invert",
        bundle("example-invert-cpp"),
        "--tiles",
        "3",
        "--check-tiles",
        "--fill",
        "0.25,0.5,0.75,1",
        "--expect",
        "3,3,0.75,0.5,0.25,1",
    )
    host_test(
        "cpp-invert-premultiplied",
        bundle("example-invert-cpp"),
        "--fill",
        "0.25,0.1,0.5,0.5",
        "--expect",
        "3,3,0.25,0.4,0,0.5",
    )
    host_test(
        "cpp-invert-alpha",
        bundle("example-invert-cpp"),
        "--components",
        "Alpha",
        "--depth",
        "Byte",
        "--fill",
        "0,0,0,0.25",
        "--expect",
        "3,3,0.749,0.749,0.749,0.749",
    )
    host_test(
        "cpp-interlaced-fields",
        bundle("example-interlaced-fields-cpp"),
        "--fill",
        "0.25,0.5,0.75,1",
        "--expect",
        "3,3,0.25,0.5,0.75,1",
    )
    host_test(
        "cpp-noise",
        bundle("example-noise-generator-cpp"),
        "--context",
        "OfxImageEffectContextGenerator",
        "--size",
        "16x16",
        "--tiles",
        "3",
        "--check-tiles",
        "--expect",
        "4,4,0.1881,0.0271,0.0374,1",
    )
    host_test(
        "cpp-noise-negative-time",
        bundle("example-noise-generator-cpp"),
        "--context",
        "OfxImageEffectContextGenerator",
        "--time",
        "-1500",
        "--size",
        "16x16",
        "--expect",
        "4,4,0.0105,0.0502,0.0055,1",
    )
    host_test(
        "cpp-noise-no-input",
        bundle("example-noise-generator-cpp"),
        "--context",
        "OfxImageEffectContextGeneral",
        "--output-components",
        "none",
        "--size",
        "16x16",
        "--expect",
        "4,4,0.1881,0.0271,0.0374,1",
    )
    host_test(
        "cpp-cross-fade",
        bundle("example-cross-fade-cpp"),
        "--context",
        "OfxImageEffectContextTransition",
        "--param",
        "Transition=0.25",
        "--clip",
        "SourceTo=fill:1,1,1,1",
        "--fill",
        "0.2,0.2,0.2,1",
        "--expect",
        "4,4,0.4,0.4,0.4,1",
    )
    host_test(
        "cpp-retimer",
        bundle("example-retimer-cpp"),
        "--context",
        "OfxImageEffectContextRetimer",
        "--param",
        "SourceTime=1.5",
        "--frames",
        "0-3",
        "--fill",
        "0.25,0.5,0.75,1",
        "--expect",
        "4,4,0.25,0.5,0.75,1",
    )
    host_test(
        "cpp-retimer-holds-last-frame",
        bundle("example-retimer-cpp"),
        "--param",
        "speed=1.5",
        "--frames",
        "0-3",
        "--fill",
        "0.25,0.5,0.75,1",
        "--expect",
        "3:4,4,0.25,0.5,0.75,1",
    )
    host_test(
        "cpp-gain-with-mask",
        bundle("example-gain-with-mask-cpp"),
        "--context",
        "OfxImageEffectContextGeneral",
        "--param",
        "scale=2",
        "--clip",
        "Mask=fill:0,0,0,0.5",
        "--fill",
        "0.25,0.25,0.25,1",
        "--expect",
        "5,5,0.375,0.375,0.375,1",
    )
    host_test(
        "cpp-gain-with-mask-components-off",
        bundle("example-gain-with-mask-cpp"),
        "--param",
        "scale=2",
        "--param",
        "scaleComponents=false",
        "--param",
        "scaleR=0.5",
        "--fill",
        "0.25,0.25,0.25,1",
        "--expect",
        "5,5,0.5,0.5,0.5,1",
    )
    host_test(
        "cpp-gain-with-mask-clamps",
        bundle("example-gain-with-mask-cpp"),
        "--depth",
        "Byte",
        "--param",
        "scale=3",
        "--fill",
        "0.5,0.25,0,1",
        "--expect",
        "5,5,1,0.75,0,1",
    )
    host_test(
        "cpp-gain-with-mask-components",
        bundle("example-gain-with-mask-cpp"),
        "--param",
        "scale=2",
        "--param",
        "scaleR=0.5",
        "--fill",
        "0.25,0.25,0.25,0.5",
        "--expect",
        "5,5,0.25,0.5,0.5,0.5",
    )
    host_test(
        "cpp-choice-params",
        bundle("example-choice-params-cpp"),
        "--param",
        "red_choice=1",
        "--param",
        "green_choice=2",
        "--param",
        "blue_choice=blue_0.5",
        "--fill",
        "0.5,1,0.5,1",
        "--expect",
        "4,4,0.25,0.5,0.25,1",
    )
    host_test(
        "cpp-choice-params-defaults",
        bundle("example-choice-params-cpp"),
        "--fill",
        "0.5,0.25,0.75,1",
        "--expect",
        "4,4,0.5,0.25,0.75,1",
    )
    host_test(
        "cpp-gamma",
        bundle("example-gamma-and-dot-cpp"),
        "--plugin",
        "org.openeffects.cpp.gamma",
        "--param",
        "gamma=0.5",
        "--fill",
        "0.5,0.5,0.5,1",
        "--expect",
        "4,4,0.25,0.25,0.25,1",
    )
    host_test(
        "cpp-gamma-byte",
        bundle("example-gamma-and-dot-cpp"),
        "--plugin",
        "org.openeffects.cpp.gamma",
        "--depth",
        "Byte",
        "--param",
        "gamma=0.5",
        "--fill",
        "0.5,0.5,0.5,1",
        "--expect",
        "4,4,0.251,0.251,0.251,1",
    )
    host_test(
        "cpp-gamma-premultiplied",
        bundle("example-gamma-and-dot-cpp"),
        "--plugin",
        "org.openeffects.cpp.gamma",
        "--param",
        "gamma=0.5",
        "--fill",
        "0.25,0.5,0,0.5",
        "--expect",
        "4,4,0.125,0.5,0,0.5",
    )
    host_test(
        "cpp-dot",
        bundle("example-gamma-and-dot-cpp"),
        "--plugin",
        "org.openeffects.cpp.dot",
        "--context",
        "OfxImageEffectContextGenerator",
        "--param",
        "position=4.5,4.5",
        "--param",
        "radius=3",
        "--param",
        "colour=1,0.5,0.25,0.5",
        "--size",
        "16x16",
        "--expect",
        "4,4,0.5,0.25,0.125,0.5",
    )
    host_test(
        "cpp-dot-clamps",
        bundle("example-gamma-and-dot-cpp"),
        "--plugin",
        "org.openeffects.cpp.dot",
        "--context",
        "OfxImageEffectContextGenerator",
        "--depth",
        "Byte",
        "--param",
        "position=4.5,4.5",
        "--param",
        "radius=3",
        "--param",
        "colour=2,-1,3,0.5",
        "--size",
        "16x16",
        "--expect",
        "4,4,1,0,1,0.5",
    )
    host_test(
        "cpp-dot-render-scale",
        bundle("example-gamma-and-dot-cpp"),
        "--plugin",
        "org.openeffects.cpp.dot",
        "--context",
        "OfxImageEffectContextGenerator",
        "--param",
        "position=32,32",
        "--param",
        "radius=16",
        "--render-scale",
        "0.5",
        "--expect",
        "16,16,0.9922,0.9922,0.9922,0.9922",
        "--expect",
        "23,16,0.1172,0.1172,0.1172,0.1172",
    )
    host_test(
        "cpp-dot-no-input",
        bundle("example-gamma-and-dot-cpp"),
        "--plugin",
        "org.openeffects.cpp.dot",
        "--context",
        "OfxImageEffectContextGeneral",
        "--output-components",
        "none",
        "--param",
        "position=4.5,4.5",
        "--param",
        "radius=3",
        "--expect",
        "4,4,1,1,1,1",
    )
    host_test(
        "cpp-dot-overlay",
        bundle("example-gamma-and-dot-cpp"),
        "--plugin",
        "org.openeffects.cpp.dot",
        "--context",
        "OfxImageEffectContextGenerator",
        "--param",
        "position=32,32",
        "--pen",
        "down",
        "35,30",
        "--pen",
        "move",
        "45,40",
        "--pen",
        "up",
        "45,40",
        "--expect-param",
        "position=42,42",
        "--draw",
        "--expect-draws",
        "2",
    )
    host_test(
        "cpp-param-behaviour",
        bundle("example-param-behaviour-cpp"),
        "--press",
        "push",
        "--fill",
        "0.25,0.5,0.75,1",
        "--expect",
        "4,4,0.25,0.5,0.75,1",
    )
    host_test(
        "cpp-param-types",
        bundle("example-param-types-cpp"),
        "--fill",
        "0.25,0.5,0.75,1",
        "--expect",
        "4,4,0.25,0.5,0.75,1",
    )
    host_test(
        "cpp-param-types-generator",
        bundle("example-param-types-cpp"),
        "--context",
        "OfxImageEffectContextGenerator",
        "--output-components",
        "none",
        "--expect",
        "4,4,0,0,0,0",
    )
    host_test(
        "cpp-gpu-gain",
        bundle("example-gpu-gain-cpp"),
        "--param",
        "gain=2,1,1",
        "--fill",
        "0.5,0.25,1,1",
        "--size",
        "32x16",
        "--row-padding",
        "16",
        "--origin",
        "3,5",
        "--tiles",
        "2",
        "--expect",
        "6,8,1,0.25,1,1",
        "--expect",
        "34,20,1,0.25,1,1",
    )
    if platform.is_macos:
        host_test(
            "cpp-gpu-gain-metal",
            bundle("example-gpu-gain-cpp"),
            "--gpu",
            "metal",
            "--param",
            "gain=2,1,1",
            "--fill",
            "0.5,0.25,1,1",
            "--size",
            "32x16",
            "--row-padding",
            "16",
            "--origin",
            "3,5",
            "--tiles",
            "2",
            "--expect",
            "6,8,1,0.25,1,1",
            "--expect",
            "34,20,1,0.25,1,1",
        )
        host_test(
            "cpp-gpu-gain-metal-row-padding",
            bundle("example-gpu-gain-cpp"),
            "--gpu",
            "metal",
            "--row-padding",
            "3",
            "--param",
            "gain=2,1,1",
            "--fill",
            "0.5,0.25,1,1",
            "--expect",
            "6,8,1,0.25,1,1",
        )
    elif BUILD_CUDA and cuda_include:
        host_test(
            "cpp-gpu-gain-cuda",
            bundle("example-gpu-gain-cpp"),
            "--gpu",
            "cuda",
            "--param",
            "gain=2,1,1",
            "--fill",
            "0.5,0.25,1,1",
            "--size",
            "32x16",
            "--row-padding",
            "16",
            "--origin",
            "3,5",
            "--tiles",
            "2",
            "--expect",
            "6,8,1,0.25,1,1",
            "--expect",
            "34,20,1,0.25,1,1",
        )
    # `pcons test` builds the programs under test first; make the test host
    # depend on the bundles so that they are built too.
    testhost.depends(*[b for _, b, _ in plugins], on_change=False)

    # `install`: the same bundles again, into the system plugin directory.
    install_dir = Path(PLUGIN_INSTALLDIR or DEFAULT_INSTALLDIR)
    installed = [
        create_macos_bundle(
            project,
            env,
            plugin,
            bundle_dir=install_dir / f"{plugin.name}.ofx.bundle",
            info_plist=plist,
            arch_subdir=ARCH_DIR,
        )
        for plugin, _, plist in plugins
    ]
    project.Alias("install", *installed)

    # -----------------------------------------------------------------------
    # `kit`: the OpenFX test kit, for testing hosts and plugins and trying out
    # the string lifetimes of issue #273. The kit is a .tgz of the test host,
    # TestProps, a copy of TestProps built with AddressSanitizer along with the
    # sanitizer runtime that it needs, a sample configuration and
    # TestHost/kit/README.md. The kit is built only when requested by name:
    # `uvx pcons -B build/pcons/kit BUILD_PLUGINS=1 kit` (add BUILD_UNIVERSAL=1
    # on macOS).
    # -----------------------------------------------------------------------

    kit_platform = (
        "macos-universal"
        if platform.is_macos and BUILD_UNIVERSAL
        else "macos-" + platform.arch
        if platform.is_macos
        else "windows-x64"
        if platform.is_windows
        else "linux-" + platform.arch
    )
    kit_name = f"openfx-test-kit-{kit_platform}"
    kit_root = project.build_dir / "kit"
    kit_dir = kit_root / kit_name

    # TestProps again, with AddressSanitizer but without UBSan, so that a host
    # needs to load only one sanitizer runtime.
    asan_env = tp_env.clone()
    if platform.is_windows:
        asan_env.cxx.flags.append("/fsanitize=address")
    else:
        asan_env.cxx.flags.extend(["-fsanitize=address", "-fno-omit-frame-pointer"])
        asan_env.link.flags.append("-fsanitize=address")
    asan_plugin = plugin_library(
        "example-TestProps-asan", examples_dir / "TestProps", env=asan_env
    )

    def kit_bundle(directory: str, plugin, plist) -> list:
        """Install a plugin bundle into the kit, returning the installed binary
        and plist for the archive to list."""
        contents = kit_dir / directory / f"{plugin.name}.ofx.bundle" / "Contents"
        return [
            project.Install(contents / ARCH_DIR, [plugin], no_prefix=True),
            project.Install(contents, [plist], no_prefix=True),
        ]

    def asan_runtime() -> list[Path]:
        """Find the AddressSanitizer runtime that the toolchain links against,
        to ship alongside the sanitized plugin."""

        def run(*cmd: str) -> str:
            try:
                return subprocess.run(
                    cmd, capture_output=True, text=True, check=True
                ).stdout.strip()
            except (OSError, subprocess.CalledProcessError):
                return ""

        if platform.is_macos:
            found = [
                Path(run("xcrun", "clang", "-print-resource-dir"))
                / "lib"
                / "darwin"
                / "libclang_rt.asan_osx_dynamic.dylib"
            ]
        elif platform.is_windows:
            tools = os.environ.get("VCToolsInstallDir", "")
            found = [
                Path(tools)
                / "bin"
                / "Hostx64"
                / "x64"
                / "clang_rt.asan_dynamic-x86_64.dll"
            ]
        else:
            lib = Path(
                run(os.environ.get("CXX", "g++"), "-print-file-name=libasan.so")
            ).resolve()
            # gcc-toolset's libasan.so is a linker script that refers to the
            # actual library.
            if lib.is_file() and lib.read_bytes().startswith(b"/* GNU ld script"):
                inputs = re.findall(r"INPUT\s*\(\s*(\S+)", lib.read_text())
                lib = Path(inputs[0]) if inputs else lib  # by its soname
            found = [lib]
        found = [f for f in found if f.is_file()]
        if not found:
            print("pcons-build.py: no AddressSanitizer runtime found to put in the kit")
        return found

    build_info = write_file(
        kit_dir / "BUILD-INFO.txt",
        f"{kit_name}\ncommit {git_commit()}\n",
    )
    kit_files = [
        project.Install(kit_dir / "bin", [testhost]),
        *kit_bundle("plugins", test_props[0], test_props[2]),
        *kit_bundle("plugins-asan", asan_plugin, plugin_plist(asan_plugin.name)),
        project.InstallAs(
            kit_dir / "README.md", root / "TestHost" / "kit" / "README.md"
        ),
        project.Install(
            kit_dir / "config", sorted((root / "TestHost" / "kit").glob("*.toml"))
        ),
        project.Install(kit_dir / "asan", asan_runtime()),
    ]
    for t in [asan_plugin, *kit_files]:
        t.build_tier = "manual"
    # Paths in the archive are relative to base_dir, which is relative to the
    # build directory the archiver runs in.
    kit = project.Tarfile(
        env,
        output=project.build_dir / "dist" / f"{kit_name}.tgz",
        sources=[*kit_files, build_info],
        compression="gzip",
        base_dir=kit_root.relative_to(project.build_dir),
    )
    kit.build_tier = "manual"
    project.Alias("kit", kit)

# ---------------------------------------------------------------------------
# Property metadata generation: `pcons run gen-props`. The generated headers
# and docs are committed, so this is a deliberate action, not a build step.
# ---------------------------------------------------------------------------

# The openfx-cpp headers that gen-props writes. `format` and `coverage` skip them.
GENERATED_HEADERS = {
    "ofxEnums.h",
    "ofxPropSetAccessors.h",
    "ofxPropsMetadata.h",
    "ofxPropsBySet.h",
    "ofxStatusStrings.h",
    "ofxColourspaceList.h",
    "ofxSuiteList.h",
}


@project.cli_command()
def gen_props() -> None:
    """Regenerate the openfx-cpp property headers, include/ofxMetadata.json and the property reference docs from include/*.h."""
    for script in ["gen-props.py", "gen-props-doc.py"]:
        subprocess.run(
            ["uv", "run", str(root / "scripts" / script), "-v"], cwd=root, check=True
        )


# ---------------------------------------------------------------------------
# Coverage: `pcons run coverage` in a COVERAGE=1 build runs the tests. The report
# covers the bindings, the test host and the plugins written with the bindings,
# but not the generated headers, whose getters are tested through the generator.
# ---------------------------------------------------------------------------


@project.cli_command()
def coverage() -> None:
    """Run the tests, write their coverage to <build>/coverage/index.html and
    print a summary. Needs a COVERAGE=1 build; uses gcovr."""
    # Counts left by an earlier build don't merge correctly into a rebuilt
    # binary's, so every report starts from a fresh test run.
    for counts in project.build_dir.rglob("*.gcda"):
        counts.unlink()
    tests = subprocess.run(
        [sys.executable, "-m", "pcons", "-B", str(project.build_dir), "test"],
        cwd=root,
        check=False,
    )
    if tests.returncode:
        print("coverage: some tests failed; the report covers the run as it was")
    report = project.build_dir / "coverage"
    report.mkdir(parents=True, exist_ok=True)
    # gcov for gcc's notes, llvm-cov's gcov mode for clang's. The llvm-cov
    # beside the compiler matches its version; Linux distributions install
    # it there, with only a versioned name on the PATH.
    if platform.is_macos:
        gcov = "xcrun llvm-cov gcov"
    elif isinstance(env.toolchain, LlvmToolchain):
        compiler = shutil.which(str(env.cxx.cmd))
        beside = compiler and Path(compiler).resolve().with_name("llvm-cov")
        llvm_cov = (
            str(beside) if beside and beside.exists() else shutil.which("llvm-cov")
        )
        if not llvm_cov:
            raise SystemExit("coverage: no llvm-cov beside the compiler or on the PATH")
        gcov = f"{llvm_cov} gcov"
    else:
        gcov = "gcov"
    filters = [
        "openfx-cpp/include/",
        "TestHost/include/",
        "TestHost/src/",
        "Examples/CppGain/",
        "Examples/TestProps/",
    ]
    result = subprocess.run(
        [
            "uvx",
            "gcovr",
            "--root",
            str(root),
            "--object-directory",
            str(project.build_dir),
            "--gcov-executable",
            gcov,
            *[arg for path in filters for arg in ("--filter", path)],
            *[
                arg
                for header in sorted(GENERATED_HEADERS)
                for arg in ("--exclude", f".*/{re.escape(header)}$")
            ],
            "--exclude-throw-branches",
            "--exclude-unreachable-branches",
            "--merge-mode-functions",
            "separate",
            "--html-details",
            str(report / "index.html"),
            "--print-summary",
        ],
        cwd=root,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        check=False,
    )
    # On a case-insensitive filesystem gcovr warns about every path with ".."
    # in it, which is every path the build records; the warning means nothing.
    for line in result.stdout.splitlines():
        if "Cannot fix case" not in line:
            print(line)
    if result.returncode != 0:
        raise SystemExit(result.returncode)


# ---------------------------------------------------------------------------
# Formatting: `pcons run format`. Reformats only the hand-written sources of
# the openfx-cpp bindings and their test host/examples.
# ---------------------------------------------------------------------------


@project.cli_command(name="format")
def format_sources() -> None:
    """Run clang-format over the openfx-cpp bindings, the test host, and
    the example plugins that use the bindings. The rest of the repository is not
    covered."""
    openfx_cpp = root / "openfx-cpp" / "include" / "openfx"
    sources = [
        p
        for pattern in ["*.h", "plugin/*.h", "host/*.h"]
        for p in sorted(openfx_cpp.glob(pattern))
        if p.name not in GENERATED_HEADERS
    ]
    for pattern in [
        "TestHost/src/*.h",
        "TestHost/src/*.cpp",
        "TestHost/src/*.mm",
        "TestHost/include/ofxtest/*.h",
        "TestHost/tests/*.cpp",
        "openfx-cpp/tests/*.h",
        "openfx-cpp/tests/*.cpp",
        "openfx-cpp/examples/*/*.h",
        "openfx-cpp/examples/*/*.cpp",
        "openfx-cpp/examples/*/*.mm",
        "Examples/CppGain/*.h",
        "Examples/CppGain/*.cpp",
        "Examples/CppGain/*.mm",
        "Examples/TestProps/*.cpp",
    ]:
        sources.extend(sorted(root.glob(pattern)))
    subprocess.run(
        ["clang-format", "-i", *[str(p) for p in sources]], cwd=root, check=True
    )
