// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause

// openfx::host::PluginBinary: the calls it makes to a binary's entry points, and
// what it does with a path that holds no usable plugin. The host tests load the
// example bundles.

#include <ofxCore.h>
#include <openfx/host/ofxPluginBinary.h>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

#include "harness.h"
#include "log_capture.h"
#include "plugins/set_host.h"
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

// A host whose only suite is the SetHostTest that plugins/set_host.cpp fills in.
struct StubHost {
  explicit StubHost(OfxStatus reply = kOfxStatOK) { test.reply = reply; }
  StubHost(const StubHost&) = delete;
  StubHost& operator=(const StubHost&) = delete;

  static const void* fetchSuite(OfxPropertySetHandle handle, const char* name, int) {
    return std::strcmp(name, kSetHostTestSuite) == 0 ? handle : nullptr;
  }

  SetHostTest test{};
  OfxHost ofx{reinterpret_cast<OfxPropertySetHandle>(&test), fetchSuite};
};

// Copies the set_host plugin to a path of the test's own, so that each test loads it
// afresh, and returns the path.
fs::path copyPlugin(const fs::path& to) {
  fs::create_directories(to.parent_path());
  fs::copy_file(OPENFX_TEST_SET_HOST, to);
  return to;
}

bool isLoaded(const fs::path& library) {
#ifdef _WIN32
  return GetModuleHandleW(library.wstring().c_str()) != nullptr;
#else
  void* handle = dlopen(library.c_str(), RTLD_NOW | RTLD_NOLOAD);
  if (handle)
    dlclose(handle);
  return handle != nullptr;
#endif
}

}  // namespace

TEST_CASE(a_binary_gets_the_host_before_it_is_asked_for_its_plugins) {
  const tests::TempDir dir;
  const fs::path file = copyPlugin(dir / "SetHost.ofx");
  StubHost stub;
  const auto binaries = host::PluginBinary::load(file, &stub.ofx);
  CHECK(stub.test.setHostCall == 1);
  CHECK(stub.test.getNumberCall == 2);
  CHECK(binaries.size() == 1);
  CHECK(binaries.at(0)->plugins().size() == 1);
  CHECK(!binaries.at(0)->declined());
  CHECK(isLoaded(file));
}

// OfxSetHost returns kOfxStatFailed: the binary is skipped, without a warning, and
// unloaded.
TEST_CASE(a_binary_that_is_not_for_this_host_is_skipped_silently) {
  const tests::TempDir dir;
  const fs::path file = copyPlugin(dir / "SetHost.ofx");
  const tests::LogCapture log(openfx::Logger::Level::Info);
  StubHost stub(kOfxStatFailed);
  CHECK(host::PluginBinary::load(file, &stub.ofx).empty());
  CHECK(stub.test.setHostCall == 1);
  CHECK(stub.test.getNumberCall == 0);
  CHECK(log.messages.empty());
  CHECK(!isLoaded(file));

  const host::PluginBinary binary(file, &stub.ofx);
  CHECK(binary.declined());
  CHECK(binary.plugins().empty());
}

// The search covers subdirectories and links to directories, but not a bundle or a
// directory whose name starts with '@'.
TEST_CASE(loading_a_directory_searches_its_subdirectories) {
  const tests::TempDir dir;
  const auto addBundle = [&](const fs::path& parent, const std::string& name) {
    copyPlugin(dir.path() / parent / (name + ".bundle") / "Contents" /
               host::detail::archDirs().at(0) / name);
  };
  addBundle("plugins", "Top.ofx");
  addBundle("plugins", "@Off.ofx");
  addBundle("plugins/vendor/product", "Nested.ofx");
  addBundle("plugins/@old", "Old.ofx");
  addBundle("elsewhere", "Linked.ofx");
  std::vector<std::string> expected = {"Nested.ofx.bundle", "Top.ofx.bundle"};
  // Creating a link needs a privilege on Windows.
  std::error_code error;
  fs::create_directory_symlink(dir / "elsewhere", dir / "plugins" / "link", error);
  if (!error) {
    expected.insert(expected.begin(), "Linked.ofx.bundle");
    fs::create_directory_symlink(dir / "plugins", dir / "plugins" / "vendor" / "loop");
  }

  StubHost stub;
  std::vector<std::string> found;
  for (const auto& binary : host::PluginBinary::load(dir / "plugins", &stub.ofx))
    found.push_back(binary->bundlePath().filename().string());
  std::sort(found.begin(), found.end());
  CHECK(found == expected);
}

TEST_CASE(loading_a_path_that_does_not_exist_fails) {
  StubHost stub;
  const tests::TempDir dir;
  CHECK(contains(
      thrownMessage([&] { host::PluginBinary::load(dir / "Missing.ofx", &stub.ofx); }),
      "no such plugin path"));
}

// A bundle with a Contents directory but no binary for this architecture.
TEST_CASE(a_bundle_with_no_binary_for_this_architecture_fails_to_load) {
  StubHost stub;
  const tests::TempDir dir;
  const fs::path bundle = dir / "Empty.ofx.bundle";
  fs::create_directories(bundle / "Contents" / "Other-arch");
  CHECK(contains(thrownMessage([&] { host::PluginBinary::load(bundle, &stub.ofx); }),
                 "no plugin binary for this architecture"));
}

// Loading a directory of bundles skips a bundle that fails, with a warning,
// and ignores anything that is not a bundle.
TEST_CASE(loading_a_directory_skips_a_bundle_that_fails) {
  StubHost stub;
  const tests::TempDir dir;
  fs::create_directories(dir / "Empty.ofx.bundle" / "Contents");
  fs::create_directories(dir / "NotABundle");
  dir.write("Stray.ofx", "not a plugin");
  const tests::LogCapture log(openfx::Logger::Level::Warning);
  CHECK(host::PluginBinary::load(dir.path(), &stub.ofx).empty());
  CHECK(contains(log.messages, "skipping"));
  CHECK(contains(log.messages, "Empty.ofx.bundle"));
}

TEST_CASE(a_file_that_is_not_a_library_fails_to_load) {
  StubHost stub;
  const tests::TempDir dir;
  const fs::path file = dir.write("Text.ofx", "not a plugin");
  CHECK(contains(thrownMessage([&] { host::PluginBinary::load(file, &stub.ofx); }),
                 "cannot load"));
}

TEST_CASE(a_library_without_the_ofx_entry_points_fails_to_load) {
  StubHost stub;
  CHECK(contains(
      thrownMessage([&] { host::PluginBinary binary(systemLibrary(), &stub.ofx); }),
      "does not export the OFX entry points"));
}
