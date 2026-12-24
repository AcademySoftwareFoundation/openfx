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
elseif(UNIX)
  set(ARCHDIR "Linux-x86-64")
else()
  set(ARCHDIR "unknown-arch")
endif()

# Add a new OFX plugin "target".
#
# Arguments: TARGET
# Optional argument: DIR, defaults to same as TARGET (use when renaming TARGET)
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
  configure_file("${_ofx_info_plist}"
                 "${PLUGIN_INSTALLDIR}/${TARGET}.ofx.bundle/Contents/Info.plist")

  # Set symbol visibility hidden. Individual symbols are exposed via
  # __declspec(dllexport) or __attribute__((visibility("default")))
  set_target_properties(${TARGET} PROPERTIES C_VISIBILITY_PRESET hidden
                                             CXX_VISIBILITY_PRESET hidden
                                             VISIBILITY_INLINES_HIDDEN ON)

  # To install plugins: cmake --install Build
  install(
    TARGETS ${TARGET}
    DESTINATION "${PLUGIN_INSTALLDIR}/${TARGET}.ofx.bundle/Contents/${ARCHDIR}")
endfunction()
