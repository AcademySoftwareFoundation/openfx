# SPDX-License-Identifier: BSD-3-Clause

# The directory of this file, for add_ofx_plugin(). Inside a function,
# CMAKE_CURRENT_LIST_DIR is the directory of the file that calls the function,
# so record it here. (A cache variable, so that the function also finds it when
# called from a directory that didn't include this file.)
set(_OFX_CMAKE_MODULE_DIR "${CMAKE_CURRENT_LIST_DIR}" CACHE INTERNAL
    "Directory of OpenFX.cmake")

if(NOT PLUGIN_INSTALLDIR)
  if(APPLE)
    set(PLUGIN_INSTALLDIR "/Library/OFX/Plugins/OpenFX Examples")
  elseif(WIN32)
    set(PLUGIN_INSTALLDIR "C:/Program Files/Common Files/OFX/Plugins/OpenFX Examples")
  elseif(UNIX)
    set(PLUGIN_INSTALLDIR "/usr/OFX/Plugins/OpenFX Examples")
  else()
    set(PLUGIN_INSTALLDIR "/unknown-os")
  endif()
endif()

if(APPLE)
  set(ARCHDIR "MacOS")
elseif(WIN32)
  set(ARCHDIR "Win64")
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)$")
  set(ARCHDIR "Linux-aarch64")
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(i[3-6]86|x86)$")
  set(ARCHDIR "Linux-x86")
elseif(UNIX)
  set(ARCHDIR "Linux-x86-64")
else()
  set(ARCHDIR "unknown-arch")
endif()

# Make the plugin <target> export only the OFX entry points, whatever
# visibility its code and its static libraries were built with, so that it
# shares no symbols with its host or with other plugins. Hidden visibility
# alone doesn't do this: libc++ typeinfo and static libraries built with
# default visibility still export symbols.
#
# On Windows this does nothing, since a DLL exports only what is marked
# dllexport, which ofxCore.h does for the entry points. OfxSetHost is
# optional, so it is a pattern, which a linker doesn't require to match.
function(openfx_export_entry_points TARGET)
  if(APPLE)
    set(_ofx_exports "${CMAKE_CURRENT_BINARY_DIR}/${TARGET}-exports.txt")
    file(GENERATE OUTPUT "${_ofx_exports}"
         CONTENT "_OfxGetNumberOfPlugins\n_OfxGetPlugin\n_OfxSetHost*\n")
    target_link_options(${TARGET} PRIVATE
                        "LINKER:-exported_symbols_list,${_ofx_exports}")
  elseif(UNIX)
    set(_ofx_exports "${CMAKE_CURRENT_BINARY_DIR}/${TARGET}-exports.map")
    file(GENERATE OUTPUT "${_ofx_exports}"
         CONTENT "{\n  global: OfxGetNumberOfPlugins; OfxGetPlugin; OfxSetHost*;\n  local: *;\n};\n")
    target_link_options(${TARGET} PRIVATE "LINKER:--version-script=${_ofx_exports}")
  else()
    return()
  endif()
  set_property(TARGET ${TARGET} APPEND PROPERTY LINK_DEPENDS "${_ofx_exports}")
endfunction()

# Add a new OFX plugin "target".
#
# Arguments: TARGET
# Optional argument: DIR, defaults to same as TARGET (use when renaming TARGET)
#
# If OFX_PLUGIN_BUILD_DIR is set, the plugin is built into the bundle
# OFX_PLUGIN_BUILD_DIR/TARGET.ofx.bundle, which a host can load uninstalled.
# With a multi-config generator, that directory must contain $<CONFIG>.
function(add_ofx_plugin TARGET)
  if(${ARGC} GREATER 1)
    set(DIR ${ARGN})
  else()
    set(DIR ${TARGET})
  endif()
  if(APPLE)
    add_library(${TARGET} MODULE) # build as an OSX bundle
  else()
    add_library(${TARGET} SHARED) # build as shared lib/DLL
  endif()
  set_target_properties(${TARGET} PROPERTIES SUFFIX ".ofx" PREFIX "")
  target_compile_features(${TARGET} PRIVATE cxx_std_17)

  set(PLUGIN_NAME ${TARGET})
  set(PLUGIN_EXE ${TARGET}.ofx)
  set(BUNDLE_IDENTIFIER org.openeffects.plugins.${TARGET})
  set(BUNDLE_SIGNATURE "????")  # any value is OK here, ignored by modern MacOS
  set(PLUGIN_VERSION "1.0.0")

  # Locate the Info.plist template. In the OpenFX source tree it lives in
  # Examples/; in an installed/Conan package it sits next to this module
  # (lib/cmake/). Both are found from the directory of this module file, so
  # this resolves correctly regardless of the consumer's source directories.
  set(_ofx_info_plist "")
  foreach(_dir "${_OFX_CMAKE_MODULE_DIR}"
               "${_OFX_CMAKE_MODULE_DIR}/../Examples")
    if(EXISTS "${_dir}/Info.plist.in")
      set(_ofx_info_plist "${_dir}/Info.plist.in")
      break()
    endif()
  endforeach()
  if(NOT _ofx_info_plist)
    message(FATAL_ERROR "add_ofx_plugin: could not find Info.plist.in")
  endif()

  # The Info.plist goes in the build-tree bundle if there is one, otherwise
  # next to the target's other generated files. Installing copies it into the
  # installed bundle.
  if(OFX_PLUGIN_BUILD_DIR)
    set(_ofx_bundle "${OFX_PLUGIN_BUILD_DIR}/${TARGET}.ofx.bundle")
    # A DLL is a runtime output; a macOS module or Linux shared library is a
    # library output.
    set_target_properties(
      ${TARGET} PROPERTIES
      LIBRARY_OUTPUT_DIRECTORY "${_ofx_bundle}/Contents/${ARCHDIR}"
      RUNTIME_OUTPUT_DIRECTORY "${_ofx_bundle}/Contents/${ARCHDIR}")
    set(_ofx_plist_file "${_ofx_bundle}/Contents/Info.plist")
  else()
    set(_ofx_plist_file "${CMAKE_CURRENT_BINARY_DIR}/${TARGET}-Info.plist")
  endif()
  file(READ "${_ofx_info_plist}" _ofx_plist)
  string(CONFIGURE "${_ofx_plist}" _ofx_plist)
  file(GENERATE OUTPUT "${_ofx_plist_file}" CONTENT "${_ofx_plist}")

  # Set symbol visibility hidden. Individual symbols are exposed via
  # __declspec(dllexport) or __attribute__((visibility("default")))
  set_target_properties(${TARGET} PROPERTIES C_VISIBILITY_PRESET hidden
                                             CXX_VISIBILITY_PRESET hidden
                                             VISIBILITY_INLINES_HIDDEN ON)

  openfx_export_entry_points(${TARGET})

  # To install plugins: cmake --install Build
  set(_ofx_contents "${PLUGIN_INSTALLDIR}/${TARGET}.ofx.bundle/Contents")
  install(TARGETS ${TARGET} DESTINATION "${_ofx_contents}/${ARCHDIR}")
  install(FILES "${_ofx_plist_file}" DESTINATION "${_ofx_contents}")
endfunction()
