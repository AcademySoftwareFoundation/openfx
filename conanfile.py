from conan import ConanFile
from conan.tools.cmake import CMake, CMakeDeps, CMakeToolchain, cmake_layout
from conan.tools.files import copy, collect_libs, load
import os.path
import re

required_conan_version = ">=1.59.0"

class openfx(ConanFile):
	name = "openfx"
	license = "BSD-3-Clause"
	url = "https://github.com/AcademySoftwareFoundation/openfx"
	description = "OpenFX image processing plug-in standard"
	
	exports_sources = (
		"cmake/*",
		"contrib/*",
		"Examples/*",
		"HostSupport/*",
		"include/*",
		"openfx-cpp/*",
		"scripts/*",
		"Support/*",
		# The configuration headers that the test host shares with TestProps
		"TestHost/include/*",
		"CMakeLists.txt",
		"LICENSE*",
		"README.md",
		"install.md"
	)

	def set_version(self):
		# Single source of truth: the project() VERSION in CMakeLists.txt.
		cmakelists = load(self, os.path.join(self.recipe_folder, "CMakeLists.txt"))
		self.version = re.search(r"^\s*VERSION\s+([0-9.]+)", cmakelists, re.MULTILINE).group(1)

	settings = "os", "arch", "compiler", "build_type"
	options = {
		"build_examples": [True, False],
		"with_tcb_span": [True, False],
		"use_opencl": [True, False],
	}
	default_options = {
		"expat/*:shared": True,
		"build_examples": False,
		"with_tcb_span": True,
		"use_opencl": False,
		"spdlog/*:header_only": True,
		"fmt/*:header_only": True
	}

	def requirements(self):
		self.requires("expat/2.7.1") # for HostSupport
		if self.options.with_tcb_span:
			# openfx-cpp/include/openfx/ofxSpan.h needs a std::span stand-in
			# below C++20; C++20 consumers can turn this option off.
			self.requires("tcb-span/cci.20220616")
		# Everything below is used only by the example plugins.
		if self.options.build_examples:
			self.requires("opengl/system")
			self.requires("cimg/3.3.2") # to draw text into images
			self.requires("spdlog/1.13.0") # for logging
			if self.options.use_opencl:
				self.requires("opencl-icd-loader/2023.12.14")
				self.requires("opencl-headers/2023.12.14")

	def layout(self):
		cmake_layout(self)

	def generate(self):
		deps = CMakeDeps(self)
		deps.generate()

		tc = CMakeToolchain(self)
		tc.cache_variables["BUILD_EXAMPLE_PLUGINS"] = bool(self.options.build_examples)
		# The header compile check builds at C++17, so it needs tcb-span.
		tc.cache_variables["OFX_BUILD_OPENFX_CPP_CHECK"] = bool(self.options.with_tcb_span)
		tc.generate()

	def build(self):
		cmake = CMake(self)
		# The package ships no tests, so the package build skips the tests.
		cmake.configure(variables={"OFX_BUILD_OPENFX_CPP_TESTS": False})
		cmake.build()

	def package(self):
		src = self.source_folder
		pkg = self.package_folder
		inc = os.path.join(pkg, "include")

		# Headers, all under include/ following the standard layout. The OFX C
		# API headers sit at the root; the host- and plugin-support headers go
		# into namespaced subdirectories.
		copy(self, "*.h", src=os.path.join(src, "include"), dst=inc)
		# The headers' metadata as JSON, for bindings in other languages.
		copy(self, "ofxMetadata*.json", src=os.path.join(src, "include"), dst=inc)
		# The C++ bindings are already namespaced as openfx/..., so they go
		# straight into include/ alongside the C API headers.
		copy(self, "*.h", src=os.path.join(src, "openfx-cpp", "include"), dst=inc)
		copy(self, "*.h", src=os.path.join(src, "HostSupport", "include"),
		     dst=os.path.join(inc, "HostSupport"))
		copy(self, "*.h", src=os.path.join(src, "Support", "include"),
		     dst=os.path.join(inc, "Support"))
		# Plugin support helper headers use a .H extension; match both cases.
		copy(self, "*.[hH]", src=os.path.join(src, "Support", "Plugins", "include"),
		     dst=os.path.join(inc, "Support", "Plugins"))
		# Header-only colour-conversion convenience library.
		copy(self, "*.h", src=os.path.join(src, "contrib", "colour"),
		     dst=os.path.join(inc, "contrib", "colour"))

		# The CMake build module (add_ofx_plugin) goes in lib/cmake, alongside
		# the Info.plist template it needs, so it resolves relative to itself
		# when consumed from the package (see cmake/OpenFX.cmake).
		cmake_dst = os.path.join(pkg, "lib", "cmake")
		copy(self, "OpenFX.cmake", src=os.path.join(src, "cmake"), dst=cmake_dst)
		copy(self, "Info.plist.in", src=os.path.join(src, "Examples"), dst=cmake_dst)

		# License in a per-package subdir so installing many packages into one
		# prefix (as aswf-docker does) doesn't clash; other docs under res/.
		copy(self, "LICENSE*", src=src, dst=os.path.join(pkg, "licenses", "openfx"))
		copy(self, "README.md", src=src, dst=os.path.join(pkg, "res", "openfx"))
		copy(self, "install.md", src=src, dst=os.path.join(pkg, "res", "openfx"))

		# Static libraries, then any built example plugins.
		lib = os.path.join(pkg, "lib")
		bin = os.path.join(pkg, "bin")
		copy(self, "*.a", src=self.build_folder, dst=lib, keep_path=False)
		copy(self, "*.lib", src=self.build_folder, dst=lib, keep_path=False)
		copy(self, "*.ofx", src=self.build_folder, dst=bin, keep_path=False)
		copy(self, "*.dll", src=self.build_folder, dst=bin, keep_path=False)
		copy(self, "*.so", src=self.build_folder, dst=bin, keep_path=False)

	def package_info(self):
		libs = collect_libs(self)

		self.cpp_info.set_property("cmake_build_modules", [os.path.join("lib", "cmake", "OpenFX.cmake")])
		self.cpp_info.components["Api"].includedirs = ["include"]
		self.cpp_info.components["openfx-cpp"].includedirs = ["include"]
		self.cpp_info.components["openfx-cpp"].requires = ["Api"]
		if self.options.with_tcb_span:
			self.cpp_info.components["openfx-cpp"].requires += ["tcb-span::tcb-span"]
		# Header-only colour-conversion convenience library (contrib/colour).
		self.cpp_info.components["ColourConvert"].includedirs = ["include/contrib/colour"]
		self.cpp_info.components["HostSupport"].libs = [i for i in libs if "OfxHost" in i]
		self.cpp_info.components["HostSupport"].includedirs = ["include/HostSupport"]
		self.cpp_info.components["HostSupport"].requires = ["Api", "expat::expat"]
		if self.settings.os == "Linux":
			# dlopen(), in libdl on glibc before 2.34
			self.cpp_info.components["HostSupport"].system_libs = ["dl"]
		self.cpp_info.components["Support"].libs = [i for i in libs if "OfxSupport" in i]
		self.cpp_info.components["Support"].includedirs = ["include/Support", "include/Support/Plugins"]
		self.cpp_info.components["Support"].requires = ["Api"]
		# The libraries are built with OFX_SUPPORTS_OPENGLRENDER (the CMake
		# default), which changes the layout of their classes: their users
		# must be compiled with it too.
		for component in ("HostSupport", "Support"):
			self.cpp_info.components[component].defines = ["OFX_SUPPORTS_OPENGLRENDER"]
		if self.options.build_examples:
			# The packaged example plugins use these; consumers of the
			# libraries alone (build_examples=False) need only expat.
			self.cpp_info.components["Support"].requires += ["opengl::opengl", "cimg::cimg"]
			self.cpp_info.components["HostSupport"].requires += ["spdlog::spdlog"]
			if self.options.use_opencl:
				self.cpp_info.components["Support"].requires += [
					"opencl-icd-loader::opencl-icd-loader", "opencl-headers::opencl-headers"]
