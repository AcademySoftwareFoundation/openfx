// Copyright OpenFX and contributors to the OpenFX project.
// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <ofxCore.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "openfx/host/ofxStringLifetime.h"
#include "openfx/ofxLog.h"

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#else
#  include <dlfcn.h>
#endif

namespace openfx::host {

// Implementation details for PluginBinary::load and standardPluginPaths.
namespace detail {

// Architecture directories to try inside a bundle, most specific first
// (see Documentation/sources/Reference/ofxPackaging.rst).
inline std::vector<std::string> archDirs() {
#if defined(__APPLE__)
  // MacOS plug-ins are universal binaries and live in a single "MacOS"
  // directory; "MacOS-x86-64" is kept only for old, Intel-only bundles.
  return {"MacOS", "MacOS-x86-64"};
#elif defined(_WIN32)
#  if defined(_M_ARM64) || defined(_M_ARM64EC) || defined(__aarch64__) || \
      defined(__arm64__)
  return {"Win-arm64ec", "Win64", "Win32"};
#  else
  return {"Win64", "Win32"};
#  endif
#elif defined(__linux__)
#  if defined(__x86_64__)
  return {"Linux-x86-64"};
#  elif defined(__i386__)
  return {"Linux-x86"};
#  elif defined(__aarch64__)
  return {"Linux-aarch64"};
#  else
  return {};
#  endif
#else
  return {};
#endif
}

inline std::filesystem::path binaryInBundle(const std::filesystem::path& bundle) {
  const std::filesystem::path base = bundle.stem();  // Foo.ofx
  for (const auto& arch : archDirs()) {
    std::filesystem::path candidate = bundle / "Contents" / arch / base;
    if (std::filesystem::exists(candidate))
      return candidate;
  }
  throw std::runtime_error("no plugin binary for this architecture in " +
                           bundle.string());
}

inline bool hasBundleSuffix(const std::filesystem::path& p) {
  return p.extension() == ".bundle" && p.stem().extension() == ".ofx";
}

inline bool isBundleDir(const std::filesystem::path& p) {
  return std::filesystem::is_directory(p) && hasBundleSuffix(p);
}

// Adds the bundles in a directory and its subdirectories to bundles. As the
// packaging specification requires, this skips every name that starts with '@'. It
// follows symbolic links, and visited keeps a link to a parent directory from making
// it loop. A directory that can't be read counts as empty.
inline void findBundles(const std::filesystem::path& dir,
                        std::set<std::filesystem::path>& visited,
                        std::vector<std::filesystem::path>& bundles) {
  std::error_code ignored;
  if (!visited.insert(std::filesystem::canonical(dir, ignored)).second)
    return;
  for (const auto& entry : std::filesystem::directory_iterator(dir, ignored)) {
    const std::filesystem::path& path = entry.path();
    if (path.filename().native().front() == '@' || !entry.is_directory(ignored))
      continue;
    if (hasBundleSuffix(path))
      bundles.push_back(path);
    else
      findBundles(path, visited, bundles);
  }
}

// The bundle that contains a binary (Foo.ofx.bundle/Contents/<arch>/Foo.ofx),
// or the binary itself if it isn't in a bundle.
inline std::filesystem::path bundleOf(const std::filesystem::path& binary) {
  const std::filesystem::path contents = binary.parent_path().parent_path();
  if (contents.filename() == "Contents" && hasBundleSuffix(contents.parent_path()))
    return contents.parent_path();
  return binary;
}

// A loaded library, which is closed again unless keep() is called.
class Library {
 public:
  explicit Library(const std::filesystem::path& path) {
#ifdef _WIN32
    handle_ = LoadLibraryW(path.wstring().c_str());
    if (!handle_)
      throw std::runtime_error("cannot load " + path.string());
#else
    handle_ = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!handle_)
      throw std::runtime_error("cannot load " + path.string() + ": " + dlerror());
#endif
  }
  ~Library() {
    if (!handle_)
      return;
#ifdef _WIN32
    FreeLibrary(handle_);
#else
    dlclose(handle_);
#endif
  }
  Library(const Library&) = delete;
  Library& operator=(const Library&) = delete;

  // The function that the library exports by this name, or null.
  template <typename Function>
  Function* find(const char* name) const {
#ifdef _WIN32
    return reinterpret_cast<Function*>(GetProcAddress(handle_, name));
#else
    return reinterpret_cast<Function*>(dlsym(handle_, name));
#endif
  }

  void keep() { handle_ = nullptr; }

 private:
#ifdef _WIN32
  HMODULE handle_ = nullptr;
#else
  void* handle_ = nullptr;
#endif
};

}  // namespace detail

// One plugin binary (.ofx) and the OfxPlugin structs it exports.
class PluginBinary {
 public:
  // Accepts a .ofx.bundle directory, a bare .ofx binary, or a directory
  // containing bundles, and loads each of those bundles. Subdirectories are
  // searched too, except those whose names start with '@'. Bundles in a
  // directory that fail to load are skipped with a warning. Binaries that are
  // not for this host are left out. The constructor describes the host argument.
  static std::vector<std::unique_ptr<PluginBinary>> load(
      const std::filesystem::path& path, const OfxHost* host) {
    namespace fs = std::filesystem;
    std::vector<std::unique_ptr<PluginBinary>> out;
    const auto add = [&](const fs::path& binary) {
      auto loaded = std::make_unique<PluginBinary>(binary, host);
      if (!loaded->declined())
        out.push_back(std::move(loaded));
    };
    if (detail::isBundleDir(path)) {
      add(detail::binaryInBundle(path));
    } else if (fs::is_directory(path)) {
      std::set<fs::path> visited;
      std::vector<fs::path> bundles;
      detail::findBundles(path, visited, bundles);
      std::sort(bundles.begin(), bundles.end());
      for (const auto& b : bundles) {
        try {
          add(detail::binaryInBundle(b));
        } catch (const std::exception& e) {
          openfx::Logger::warn("skipping {}: {}", b.string(), e.what());
        }
      }
    } else if (fs::exists(path)) {
      add(path);
    } else {
      throw std::runtime_error("no such plugin path: " + path.string());
    }
    return out;
  }

  // Loads one binary, and makes the calls that the specification requires, in order:
  // OfxSetHost, if the binary has it, then OfxGetNumberOfPlugins and OfxGetPlugin.
  // The host must be ready for the plugin to use, with its properties and suites set.
  // It must stay valid until setHost gives the plugin a host.
  //
  // If the binary is not for this host (OfxSetHost returns kOfxStatFailed), declined()
  // is true and there are no plugins.
  //
  // A binary with plugins is never unloaded, because the OfxPlugin structs and the
  // binary's static data may still be in use.
  PluginBinary(const std::filesystem::path& binary, const OfxHost* host)
      : path_(binary), bundlePath_(detail::bundleOf(binary)) {
    detail::Library library(binary);
    const auto setHost = library.find<decltype(OfxSetHost)>("OfxSetHost");
    const auto getNumber =
        library.find<decltype(OfxGetNumberOfPlugins)>("OfxGetNumberOfPlugins");
    const auto getPlugin = library.find<decltype(OfxGetPlugin)>("OfxGetPlugin");
    if (!getNumber || !getPlugin)
      throw std::runtime_error(binary.string() + " does not export the OFX entry points");
    if (setHost) {
      Strings::EntryCall call;
      declined_ = setHost(host) == kOfxStatFailed;
    }
    if (declined_) {
      openfx::Logger::debug("{} is not for this host", binary.string());
      return;
    }
    int n = getNumber();
    for (int i = 0; i < n; ++i)
      if (OfxPlugin* p = getPlugin(i))
        plugins_.push_back(p);
    library.keep();
    openfx::Logger::debug("loaded {} ({} plugin{})", binary.string(), n,
                          n == 1 ? "" : "s");
  }

  PluginBinary(const PluginBinary&) = delete;
  PluginBinary& operator=(const PluginBinary&) = delete;

  const std::filesystem::path& path() const { return path_; }
  // The bundle that contains the binary, or the binary itself if it isn't in a
  // bundle. This is the path that kOfxPluginPropFilePath gives a plugin.
  const std::filesystem::path& bundlePath() const { return bundlePath_; }
  const std::vector<OfxPlugin*>& plugins() const { return plugins_; }
  // Whether the binary is not for this host.
  bool declined() const { return declined_; }

 private:
  std::filesystem::path path_;
  std::filesystem::path bundlePath_;
  std::vector<OfxPlugin*> plugins_;
  bool declined_ = false;
};

// The plugin search path a host should use by default: OFX_PLUGIN_PATH,
// followed by the platform's standard install directory (see
// Documentation/sources/Reference/ofxPackaging.rst). Entries are not checked
// for existence; callers should do that.
inline std::vector<std::filesystem::path> standardPluginPaths() {
  std::vector<std::filesystem::path> paths;

  // The packaging spec gives ';' for Windows and macOS and ':' for Linux.
#if defined(_WIN32) || defined(__APPLE__)
  constexpr char kSeparator = ';';
#else
  constexpr char kSeparator = ':';
#endif

  if (const char* envPath = std::getenv("OFX_PLUGIN_PATH")) {
    std::string s(envPath);
    std::size_t start = 0;
    while (start <= s.size()) {
      std::size_t end = s.find(kSeparator, start);
      if (end == std::string::npos)
        end = s.size();
      if (end > start)
        paths.emplace_back(s.substr(start, end - start));
      start = end + 1;
    }
  }

#if defined(_WIN32)
  // The Windows standard location is %CommonProgramFiles%\OFX\Plugins. The
  // literal "C:\Program Files\Common Files\OFX\Plugins" is the deprecated
  // English-locale fallback, which the packaging doc keeps for backwards
  // compatibility.
  wchar_t commonProgramFiles[MAX_PATH];
  DWORD len =
      GetEnvironmentVariableW(L"CommonProgramFiles", commonProgramFiles, MAX_PATH);
  if (len > 0 && len < MAX_PATH)
    paths.push_back(std::filesystem::path(commonProgramFiles) / "OFX" / "Plugins");
  paths.push_back("C:\\Program Files\\Common Files\\OFX\\Plugins");
#elif defined(__APPLE__)
  paths.push_back("/Library/OFX/Plugins");
#else
  paths.push_back("/usr/OFX/Plugins");
#endif

  return paths;
}

}  // namespace openfx::host
