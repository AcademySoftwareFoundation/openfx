// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

// openfx::host::PluginBinary: what it does with a path that holds no usable
// plugin. Loading a real plugin is left to the host tests, which load the
// example bundles.

#include <openfx/host/ofxPluginBinary.h>

#include <filesystem>
#include <stdexcept>
#include <string>

#include "harness.h"
#include "log_capture.h"
#include "temp_dir.h"

namespace host = openfx::host;
namespace fs = std::filesystem;

namespace {

// The message of the std::runtime_error that f throws, or empty if f returns.
template <class F>
std::string thrownMessage(F&& f) {
  try {
    f();
  } catch (const std::runtime_error& e) {
    return e.what();
  }
  return {};
}

bool contains(const std::string& text, const std::string& part) {
  return text.find(part) != std::string::npos;
}

// A shared library of the platform's own, which exports no OFX entry points.
const char* systemLibrary() {
#if defined(_WIN32)
  return "kernel32.dll";
#elif defined(__APPLE__)
  return "/usr/lib/libSystem.B.dylib";
#else
  return "libc.so.6";
#endif
}

}  // namespace

TEST_CASE(loading_a_path_that_does_not_exist_fails) {
  const tests::TempDir dir;
  CHECK(contains(thrownMessage([&] { host::PluginBinary::load(dir / "Missing.ofx"); }),
                 "no such plugin path"));
}

// A bundle with a Contents directory but no binary for this architecture.
TEST_CASE(a_bundle_with_no_binary_for_this_architecture_fails_to_load) {
  const tests::TempDir dir;
  const fs::path bundle = dir / "Empty.ofx.bundle";
  fs::create_directories(bundle / "Contents" / "Other-arch");
  CHECK(contains(thrownMessage([&] { host::PluginBinary::load(bundle); }),
                 "no plugin binary for this architecture"));
}

// Loading a directory of bundles skips a bundle that fails, with a warning,
// and ignores anything that is not a bundle.
TEST_CASE(loading_a_directory_skips_a_bundle_that_fails) {
  const tests::TempDir dir;
  fs::create_directories(dir / "Empty.ofx.bundle" / "Contents");
  fs::create_directories(dir / "NotABundle");
  dir.write("Stray.ofx", "not a plugin");
  const tests::LogCapture log(openfx::Logger::Level::Warning);
  CHECK(host::PluginBinary::load(dir.path()).empty());
  CHECK(contains(log.messages, "skipping"));
  CHECK(contains(log.messages, "Empty.ofx.bundle"));
}

TEST_CASE(a_file_that_is_not_a_library_fails_to_load) {
  const tests::TempDir dir;
  const fs::path file = dir.write("Text.ofx", "not a plugin");
  CHECK(contains(thrownMessage([&] { host::PluginBinary::load(file); }), "cannot load"));
}

TEST_CASE(a_library_without_the_ofx_entry_points_fails_to_load) {
  CHECK(contains(thrownMessage([&] { host::PluginBinary binary(systemLibrary()); }),
                 "does not export the OFX entry points"));
}
