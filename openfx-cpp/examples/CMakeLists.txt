# The example plugins: one bundle for each directory with sources, called
# example-<directory>-cpp, as in pcons-build.py. The bindings need only C++17,
# but the examples are built at C++20 for std::span. gpu-gain always has Metal
# on macOS; OFX_SUPPORTS_OPENCLRENDER and OFX_SUPPORTS_CUDARENDER add the others.
include(OpenFX)

if(NOT cxx_std_20 IN_LIST CMAKE_CXX_COMPILE_FEATURES)
  message(STATUS "openfx-cpp: the compiler has no C++20, skipping the example plugins")
  return()
endif()

file(GLOB EXAMPLES LIST_DIRECTORIES true RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}"
  "${CMAKE_CURRENT_SOURCE_DIR}/*")
foreach(EXAMPLE IN LISTS EXAMPLES)
  set(DIR "${CMAKE_CURRENT_SOURCE_DIR}/${EXAMPLE}")
  file(GLOB SOURCES "${DIR}/*.cpp")
  if(NOT SOURCES)
    continue()
  endif()
  set(TGT example-${EXAMPLE}-cpp)
  add_ofx_plugin(${TGT} ${EXAMPLE})
  target_sources(${TGT} PRIVATE ${SOURCES})
  target_link_libraries(${TGT} PRIVATE OpenFX::openfx-cpp)
  target_compile_features(${TGT} PRIVATE cxx_std_20)

  if(EXAMPLE STREQUAL "param-types")
    target_link_libraries(${TGT} PRIVATE opengl::opengl)
  endif()
  if(EXAMPLE STREQUAL "gpu-gain")
    if(APPLE)
      target_sources(${TGT} PRIVATE "${DIR}/metalKernel.mm")
      set_source_files_properties("${DIR}/metalKernel.mm"
        PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
      target_link_libraries(${TGT} PRIVATE
        "-framework Metal" "-framework Foundation" "-framework QuartzCore")
    endif()
    if(OFX_SUPPORTS_OPENCLRENDER)
      if(APPLE)
        target_link_libraries(${TGT} PRIVATE "-framework OpenCL")
      else()
        target_link_libraries(${TGT} PRIVATE OpenCL::Headers OpenCL::OpenCL)
      endif()
    endif()
    if(OFX_SUPPORTS_CUDARENDER)
      target_sources(${TGT} PRIVATE "${DIR}/cudaKernel.cu")
    endif()
  endif()
endforeach()
