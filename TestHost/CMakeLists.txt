# SPDX-License-Identifier: BSD-3-Clause

# ofxtesthost: a command-line host for exercising plugins, built on the
# openfx-cpp host headers at C++20. See README.md.

if(NOT cxx_std_20 IN_LIST CMAKE_CXX_COMPILE_FEATURES)
  message(STATUS "TestHost: the compiler has no C++20, skipping ofxtesthost")
  return()
endif()

find_package(Threads REQUIRED)

file(GLOB OFX_TESTHOST_SOURCES CONFIGURE_DEPENDS
     "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
# Metal rendering (--gpu metal) on macOS; other platforms use MetalNone.cpp.
if(APPLE)
  list(APPEND OFX_TESTHOST_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/src/Metal.mm")
  set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/src/Metal.mm"
                              PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
endif()
add_executable(ofxtesthost ${OFX_TESTHOST_SOURCES})
target_compile_features(ofxtesthost PRIVATE cxx_std_20)
if(APPLE)
  target_link_libraries(ofxtesthost PRIVATE "-framework Metal" "-framework Foundation")
endif()
# ofxtest/: the code that the host shares with the test plugins.
target_include_directories(ofxtesthost PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(ofxtesthost PRIVATE OpenFX::openfx-cpp Threads::Threads
                                          ${CMAKE_DL_LIBS})
# Hidden visibility, so that the host exports none of the bindings' symbols
# for a plugin to bind to.
set_target_properties(ofxtesthost PROPERTIES CXX_VISIBILITY_PRESET hidden
                                             VISIBILITY_INLINES_HIDDEN ON)
# CUDA rendering (--gpu cuda) needs the headers of CUDA 12 or later, and uses
# the driver loaded at run time. Without those headers, CudaNone.cpp is used.
if(NOT APPLE)
  find_package(CUDAToolkit QUIET)
  if(CUDAToolkit_FOUND AND CUDAToolkit_VERSION VERSION_GREATER_EQUAL 12.0)
    target_include_directories(ofxtesthost SYSTEM PRIVATE ${CUDAToolkit_INCLUDE_DIRS})
    target_compile_definitions(ofxtesthost PRIVATE OFX_TESTHOST_CUDA)
    set(OFX_TESTHOST_CUDA ON)
  endif()
endif()

# ofxtesthost-tests: unit tests for the host's own code, with a test
# testhost.NAME for each tests/test_NAME.cpp, as pcons-build.py defines them.
# The program links the host's sources other than main.cpp, and takes its
# main() and harness from the openfx-cpp tests. The tests build without CUDA:
# they need no GPU, and with src/ on the include path, MSVC would find
# src/Cuda.h for <cuda.h>.
set(OFX_CPP_TESTS_DIR "${PROJECT_SOURCE_DIR}/openfx-cpp/tests")
file(GLOB OFX_TESTHOST_TEST_FILES CONFIGURE_DEPENDS
     "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_*.cpp")
set(OFX_TESTHOST_TESTED_SOURCES ${OFX_TESTHOST_SOURCES})
list(FILTER OFX_TESTHOST_TESTED_SOURCES EXCLUDE REGEX "/src/main\\.cpp$")
add_executable(ofxtesthost-tests ${OFX_TESTHOST_TESTED_SOURCES}
                                 "${OFX_CPP_TESTS_DIR}/main.cpp" ${OFX_TESTHOST_TEST_FILES})
target_compile_features(ofxtesthost-tests PRIVATE cxx_std_20)
target_include_directories(
  ofxtesthost-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include"
                            "${CMAKE_CURRENT_SOURCE_DIR}/src" "${OFX_CPP_TESTS_DIR}")
target_link_libraries(ofxtesthost-tests PRIVATE OpenFX::openfx-cpp Threads::Threads
                                                ${CMAKE_DL_LIBS})
set_target_properties(ofxtesthost-tests PROPERTIES CXX_VISIBILITY_PRESET hidden
                                                   VISIBILITY_INLINES_HIDDEN ON)
if(APPLE)
  target_link_libraries(ofxtesthost-tests PRIVATE "-framework Metal"
                                                  "-framework Foundation")
endif()
foreach(source IN LISTS OFX_TESTHOST_TEST_FILES)
  get_filename_component(file "${source}" NAME)
  get_filename_component(stem "${source}" NAME_WE)
  string(REGEX REPLACE "^test_" "" name "${stem}")
  add_test(NAME testhost.${name} COMMAND ofxtesthost-tests ${file})
  set_tests_properties(testhost.${name} PROPERTIES LABELS testhost)
endforeach()

if(NOT BUILD_EXAMPLE_PLUGINS)
  return()
endif()

# host.*: ofxtesthost run against the example and Support plugins, the same
# tests that pcons-build.py defines. Each test gives the host the path of a
# plugin's binary inside its bundle, $<TARGET_FILE:...>, and the host loads
# that bundle. OFX_PLUGIN_BUILD_DIR is the directory that holds every bundle.
function(ofx_host_test NAME)
  add_test(NAME host.${NAME} COMMAND ofxtesthost ${ARGN})
  set_tests_properties(host.${NAME} PROPERTIES LABELS host)
endfunction()

ofx_host_test(list "${OFX_PLUGIN_BUILD_DIR}" --list)
ofx_host_test(invert $<TARGET_FILE:example-Invert>
  --fill 0.25,0.5,0.75,1 --expect 3,3,0.75,0.5,0.25,0)
ofx_host_test(gain-param $<TARGET_FILE:example-Basic>
  --param scale=2 --fill 0.25,0.25,0.25,1 --expect 5,5,0.5,0.5,0.5,2)
# The host's checks fail a run whose result is wrong: a pixel of another
# value, a pixel outside the output, a parameter of another value or one that
# does not exist, or too few draw commands. --expect-draws >=N accepts N.
ofx_host_test(expect-catches-a-wrong-pixel $<TARGET_FILE:example-Invert>
  --fill 0.25,0.5,0.75,1 --expect 3,3,0.25,0.5,0.75,1)
set_tests_properties(host.expect-catches-a-wrong-pixel PROPERTIES WILL_FAIL TRUE)
ofx_host_test(expect-catches-a-pixel-outside-the-output $<TARGET_FILE:example-Invert>
  --fill 0.25,0.5,0.75,1 --size 8x8 --expect 8,3,0.75,0.5,0.25,0)
set_tests_properties(host.expect-catches-a-pixel-outside-the-output
                     PROPERTIES WILL_FAIL TRUE)
ofx_host_test(expect-param-catches-a-wrong-value $<TARGET_FILE:example-Basic>
  --param scale=2 --fill 0.25,0.25,0.25,1 --expect-param scale=3)
set_tests_properties(host.expect-param-catches-a-wrong-value PROPERTIES WILL_FAIL TRUE)
ofx_host_test(expect-param-catches-an-unknown-param $<TARGET_FILE:example-Basic>
  --fill 0.25,0.25,0.25,1 --expect-param nosuch=1)
set_tests_properties(host.expect-param-catches-an-unknown-param PROPERTIES WILL_FAIL TRUE)
ofx_host_test(expect-draws-at-least $<TARGET_FILE:example-CppGain>
  --size 32x32 --interact --draw --expect-draws >=3)
ofx_host_test(expect-draws-catches-too-few $<TARGET_FILE:example-CppGain>
  --size 32x32 --interact --draw --expect-draws >3)
set_tests_properties(host.expect-draws-catches-too-few PROPERTIES WILL_FAIL TRUE)
ofx_host_test(support-invert $<TARGET_FILE:example-Invert-support>
  --fill 0.25,0.5,0.75,1 --expect 3,3,0.75,0.5,0.25,0)
ofx_host_test(chain "${OFX_PLUGIN_BUILD_DIR}"
  --plugin net.sf.openfx.basicPlugin --param scale=2
  --plugin net.sf.openfx.invertPlugin --fill 0.25,0.25,0.25,1
  --expect 10,10,0.5,0.5,0.5,0)
ofx_host_test(chain-roundtrip "${OFX_PLUGIN_BUILD_DIR}"
  --plugin uk.co.thefoundry.OfxInvertExample
  --plugin uk.co.thefoundry.OfxInvertExample --fill 0.25,0.5,0.75,1
  --expect 3,3,0.25,0.5,0.75,1)
ofx_host_test(generator $<TARGET_FILE:example-Rectangle>
  --context OfxImageEffectContextGenerator --param colour=1,0,0,1 --size 32x32
  --expect 16,16,1,0,0,1)
ofx_host_test(generator-infinite-rod $<TARGET_FILE:example-Generator-support>
  --size 32x32)
# A host may offer no components on a generator's output, as some hosts do.
# The noise generator asks for RGBA, while the Rectangle example leaves the
# output with no components.
ofx_host_test(generator-output-components $<TARGET_FILE:example-Generator-support>
  --context OfxImageEffectContextGenerator --output-components none --size 16x16)
ofx_host_test(generator-keeps-no-components $<TARGET_FILE:example-Rectangle>
  --context OfxImageEffectContextGenerator --output-components none --size 16x16)
set_tests_properties(host.generator-keeps-no-components PROPERTIES WILL_FAIL TRUE)
ofx_host_test(rectangle-over-input $<TARGET_FILE:example-Rectangle>
  --param colour=0,1,0,1 --param corner1=8,8 --param corner2=24,24 --size 32x32
  --expect 16,16,0,1,0,1 --expect 2,2,0.0645,0.0645,0.5,1)
ofx_host_test(choice-params $<TARGET_FILE:example-ChoiceParams-support>
  --param red_choice=1 --param green_choice=1 --param blue_choice=blue_0.5
  --fill 0.5,0.5,0.5,1 --expect 4,4,0.25,0.5,0.25,1)
ofx_host_test(strchoice-unknown-uses-default $<TARGET_FILE:example-ChoiceParams-support>
  --param blue_choice=not-an-option --fill 0.5,0.5,0.5,1 --expect 4,4,0,0,0,1)
ofx_host_test(clip-prefs-identity $<TARGET_FILE:example-DepthConverter>
  --param depth=2 --fill 0.25,0.5,0.75,1 --expect 4,4,0.25,0.5,0.75,1)
ofx_host_test(many-param-types $<TARGET_FILE:example-Tester-support>
  --describe --fill 0.5,0.5,0.5,1)
ofx_host_test(dump-props $<TARGET_FILE:example-Tester-support>
  --dump-props --fill 0.5,0.5,0.5,1)
# Press a push button, as a user would by clicking it. Only a push button can
# be pressed.
ofx_host_test(press-button $<TARGET_FILE:example-Tester-support>
  --press pbButton --fill 0.5,0.5,0.5,1)
ofx_host_test(press-not-a-button $<TARGET_FILE:example-Tester-support>
  --press angleTest --fill 0.5,0.5,0.5,1)
set_tests_properties(host.press-not-a-button PROPERTIES WILL_FAIL TRUE)
ofx_host_test(props-compliance $<TARGET_FILE:example-TestProps>
  --param scale=2 --fill 0.5,0.5,0.5,1)
# A host that lacks some suites or properties. TestProps logs what is missing and
# continues. Without the image effect suite it can't check anything, so Load fails.
ofx_host_test(props-without-optional-suites $<TARGET_FILE:example-TestProps>
  --without-suite OfxMemorySuite --without-suite OfxMultiThreadSuite
  --without-suite OfxMessageSuite --param scale=2 --fill 0.5,0.5,0.5,1)
ofx_host_test(props-without-param-suite $<TARGET_FILE:example-TestProps>
  --without-suite OfxParameterSuite --fill 0.5,0.5,0.5,1)
ofx_host_test(props-failing-reads $<TARGET_FILE:example-TestProps>
  --fail-property OfxPropVersionLabel --fail-property OfxParamPropDoubleType
  --param scale=2 --fill 0.5,0.5,0.5,1)
ofx_host_test(props-needs-effect-suite $<TARGET_FILE:example-TestProps>
  --without-suite OfxImageEffectSuite --fill 0.5,0.5,0.5,1)
set_tests_properties(host.props-needs-effect-suite PROPERTIES WILL_FAIL TRUE)
# With no input in the general context, the default region of definition is
# the project window, which here doesn't start at the origin.
ofx_host_test(props-no-input $<TARGET_FILE:example-TestProps>
  --context OfxImageEffectContextGeneral --no-input --origin 10,20 --size 100x50
  --expect 50,25,0,0,0,0)
# A position default given in normalised coordinates lands in the middle of
# the project, wherever the project is.
ofx_host_test(normalised-default-position $<TARGET_FILE:example-TestProps>
  --origin 10,20 --size 100x50 --expect-param xyAbsolute=60,45
  --expect-param xy=50,25)
if(APPLE)
  # GPUGain's Metal path, given Metal buffers and the host's queue.
  ofx_host_test(gpugain-metal $<TARGET_FILE:example-GPUGain-support>
    --gpu metal --param scaleR=2 --fill 0.5,0.25,1,1 --size 32x16
    --expect 4,4,1,0.25,1,1 --expect 30,14,1,0.25,1,1)
elseif(OFX_SUPPORTS_CUDARENDER AND OFX_TESTHOST_CUDA)
  # GPUGain's CUDA path, given device memory and the host's stream.
  ofx_host_test(gpugain-cuda $<TARGET_FILE:example-GPUGain-support>
    --gpu cuda --param scaleR=2 --fill 0.5,0.25,1,1 --size 32x16
    --expect 4,4,1,0.25,1,1 --expect 30,14,1,0.25,1,1)
endif()
# TestProps tests its string parameter, then restores the parameter's original
# value.
ofx_host_test(props-keeps-param-values $<TARGET_FILE:example-TestProps>
  --param caption=mine --expect-param caption=mine --fill 0.5,0.5,0.5,1
  --expect 3,3,0.5,0.5,0.5,1)
# String lifetimes (OpenFX issue #273). TestProps holds no string longer than
# the strictest rule allows. Its audit of the host's strings passes when the
# host follows the rule that the audit checks, and catches a host that is
# stricter than that rule.
set(OFX_STRING_AUDIT "${CMAKE_CURRENT_SOURCE_DIR}/config/string-audit.toml")
ofx_host_test(strings-next-call $<TARGET_FILE:example-TestProps>
  --string-lifetime next-call --param scale=2 --fill 0.5,0.5,0.5,1)
ofx_host_test(strings-audit $<TARGET_FILE:example-TestProps>
  --config ${OFX_STRING_AUDIT} --string-lifetime same-value --param scale=2
  --fill 0.5,0.5,0.5,1)
ofx_host_test(strings-audit-catches-early-expiry $<TARGET_FILE:example-TestProps>
  --config ${OFX_STRING_AUDIT} --string-lifetime next-call --param scale=2
  --fill 0.5,0.5,0.5,1)
set_tests_properties(host.strings-audit-catches-early-expiry PROPERTIES WILL_FAIL TRUE)
ofx_host_test(cppgain $<TARGET_FILE:example-CppGain>
  --param gain=2,2,2,1 --fill 0.25,0.25,0.25,1 --expect 5,5,0.5,0.5,0.5,1)
ofx_host_test(cppgain-level $<TARGET_FILE:example-CppGain>
  --param perChannel=false --param level=2 --fill 0.25,0.25,0.25,0.5
  --expect 5,5,0.5,0.5,0.5,0.5)
ofx_host_test(cppgain-byte-rgb $<TARGET_FILE:example-CppGain>
  --depth Byte --components RGB --param gain=2,2,2,1 --param offset=0.25
  --fill 0.25,0.25,0.25,1 --expect 5,5,0.7529,0.7529,0.7529,1)
if(APPLE)
  # On Metal, rendered in tiles so that the kernel must work within the render
  # window. CppGain leaves byte images, and rows that aren't a whole number of
  # pixels, to the host, which retries them on the CPU.
  ofx_host_test(cppgain-metal $<TARGET_FILE:example-CppGain>
    --gpu metal --tiles 3 --check-tiles --param gain=2,2,2,1 --param offset=0.25
    --fill 0.25,0.25,0.25,1 --expect 5,5,0.75,0.75,0.75,1)
  ofx_host_test(cppgain-metal-byte $<TARGET_FILE:example-CppGain>
    --gpu metal --depth Byte --param gain=2,2,2,1 --param offset=0.25
    --fill 0.25,0.25,0.25,1 --expect 5,5,0.7529,0.7529,0.7529,1)
  ofx_host_test(cppgain-metal-row-padding $<TARGET_FILE:example-CppGain>
    --gpu metal --row-padding 3 --param gain=2,2,2,1 --param offset=0.25
    --fill 0.25,0.25,0.25,1 --expect 5,5,0.75,0.75,0.75,1)
endif()
# With no input connected, CppGain asks for RGBA output when the host offers
# no components.
ofx_host_test(cppgain-no-input $<TARGET_FILE:example-CppGain>
  --context OfxImageEffectContextGeneral --no-input --output-components none
  --param offset=0.25 --size 8x8 --expect 4,4,0.25,0.25,0.25,0)
# CppGain's source is attached only after the host first asks for clip
# preferences, so the host's next request must replace the plugin's first,
# default reply.
ofx_host_test(cppgain-attach-in-steps $<TARGET_FILE:example-CppGain>
  --context OfxImageEffectContextGeneral --attach-in-steps --components RGB
  --param gain=2,2,2,1 --fill 0.25,0.25,0.25,1 --expect 5,5,0.5,0.5,0.5,1)
ofx_host_test(mask-clip $<TARGET_FILE:example-Basic-support>
  --context OfxImageEffectContextGeneral --param scale=2
  --clip Mask=fill:0,0,0,0.5 --fill 0.25,0.25,0.25,1
  --expect 5,5,0.375,0.375,0.375,1)

# The actions that the host calls about a frame before rendering the frame,
# and the actions that bracket an edit.
ofx_host_test(roi-frames-needed $<TARGET_FILE:example-Basic-support>
  --context OfxImageEffectContextGeneral --param scale=2 --verbose
  --fill 0.25,0.25,0.25,1 --expect 5,5,0.5,0.5,0.5,1)
ofx_host_test(roi-frames-needed-filter $<TARGET_FILE:example-Invert-support>
  --verbose --fill 0.25,0.5,0.75,1 --expect 3,3,0.75,0.5,0.25,0)
ofx_host_test(time-domain $<TARGET_FILE:example-Basic>
  --context OfxImageEffectContextGeneral --size 32x32 --verbose)

# Colour management (OFX 1.5). A basic-style plugin under a core-style host,
# and a core-style plugin under a basic-style host, both fall back to basic.
ofx_host_test(cppgain-colour-basic $<TARGET_FILE:example-CppGain>
  --colour-management basic --verbose --param gain=2,2,2,1
  --fill 0.25,0.25,0.25,1 --expect 5,5,0.5,0.5,0.5,1)
ofx_host_test(cppgain-colour-core-host $<TARGET_FILE:example-CppGain>
  --colour-management core --colourspace ACEScct --verbose --param gain=2,2,2,1
  --fill 0.25,0.25,0.25,1 --expect 5,5,0.5,0.5,0.5,1)
# A host may hold a clip's colourspace with no value until its input is
# connected, and the output's until the plugin chooses it.
ofx_host_test(cppgain-colour-on-connect $<TARGET_FILE:example-CppGain>
  --colour-management basic --colourspace-on-connect --verbose --param gain=2,2,2,1
  --fill 0.25,0.25,0.25,1 --expect 5,5,0.5,0.5,0.5,1)
# CppGain reads the clip's preferred colourspaces, a list of strings, while
# each string the host returns expires at the host's next call.
ofx_host_test(cppgain-colour-next-call $<TARGET_FILE:example-CppGain>
  --colour-management basic --colourspace ofx_display_sdr --string-lifetime next-call
  --param gain=2,2,2,1 --fill 0.25,0.25,0.25,1 --expect 5,5,0.5,0.5,0.5,1)
# The ColourSpace examples copy the source and draw a label on the copy. The
# label starts at x=100, so a narrower frame is a plain copy.
ofx_host_test(colour-basic-basic $<TARGET_FILE:example-ColourSpace>
  --plugin io.aswf.openfx.example.ColourspacePluginBasic
  --colour-management basic --verbose --size 64x200 --fill 0.25,0.5,0.75,1
  --expect 5,5,0.25,0.5,0.75,1)
ofx_host_test(colour-core-core $<TARGET_FILE:example-ColourSpace>
  --plugin io.aswf.openfx.example.ColourspacePluginCore --colour-management core
  --verbose --size 64x200 --fill 0.25,0.5,0.75,1 --expect 5,5,0.25,0.5,0.75,1)
ofx_host_test(colour-core-full $<TARGET_FILE:example-ColourSpace>
  --plugin io.aswf.openfx.example.ColourspacePluginFull --colour-management core
  --verbose --size 64x200 --fill 0.25,0.5,0.75,1 --expect 5,5,0.25,0.5,0.75,1)
ofx_host_test(colour-core-plugin-basic-host $<TARGET_FILE:example-ColourSpace>
  --plugin io.aswf.openfx.example.ColourspacePluginCore
  --colour-management basic --verbose --size 64x200 --fill 0.25,0.5,0.75,1
  --expect 5,5,0.25,0.5,0.75,1)
ofx_host_test(colour-core-on-connect $<TARGET_FILE:example-ColourSpace>
  --plugin io.aswf.openfx.example.ColourspacePluginCore --colour-management core
  --colourspace-on-connect --verbose
  --size 64x200 --fill 0.25,0.5,0.75,1 --expect 5,5,0.25,0.5,0.75,1)
ofx_host_test(colour-core-colourspace $<TARGET_FILE:example-ColourSpace>
  --plugin io.aswf.openfx.example.ColourspacePluginCore --colour-management core
  --colourspace ACEScct --verbose --param output_colourspace=ACEScg
  --size 64x200 --fill 0.25,0.5,0.75,1 --expect 5,5,0.25,0.5,0.75,1)

# Tiles and render scale. --check-tiles also renders the whole frame at once,
# and fails if the tiled and whole renders differ.
ofx_host_test(tiles-gain $<TARGET_FILE:example-Basic>
  --tiles 3 --check-tiles --param scale=2 --fill 0.25,0.25,0.25,1
  --expect 5,5,0.5,0.5,0.5,2)
ofx_host_test(tiles-invert $<TARGET_FILE:example-Invert-support>
  --tiles 3 --check-tiles --fill 0.25,0.5,0.75,1 --expect 3,3,0.75,0.5,0.25,0)
ofx_host_test(tiles-fixed-size $<TARGET_FILE:example-Rectangle>
  --tile 7x5 --check-tiles --param colour=0,1,0,1 --param corner1=8,8
  --param corner2=24,24 --size 32x32 --expect 16,16,0,1,0,1
  --expect 2,2,0.0645,0.0645,0.5,1)
ofx_host_test(render-scale-generator $<TARGET_FILE:example-Rectangle>
  --context generator --render-scale 0.5
  --param colour=1,0,0,1 --param corner1=8,8 --param corner2=24,24 --size 32x32
  --expect 4,4,1,0,0,1 --expect 6,6,1,0,0,1)
ofx_host_test(render-scale-filter $<TARGET_FILE:example-Rectangle>
  --render-scale 0.5 --param colour=0,1,0,1 --param corner1=8,8
  --param corner2=24,24 --size 32x32 --fill 0.25,0.25,0.25,1
  --expect 6,6,0,1,0,1 --expect 1,1,0.25,0.25,0.25,1)
ofx_host_test(render-scale-tiled $<TARGET_FILE:example-Rectangle>
  --render-scale 0.5 --tiles 3 --check-tiles --param colour=0,1,0,1
  --param corner1=8,8 --param corner2=24,24 --size 32x32 --fill 0.25,0.25,0.25,1
  --expect 6,6,0,1,0,1)
# In a chain, each plugin gets the previous plugin's output at the same render
# scale, so the 64x64 frame is 32x32 at every stage.
ofx_host_test(render-scale-chain $<TARGET_FILE:example-CppGain> --render-scale 0.5
  --plugin org.openeffects.cpp.gain --param gain=2,2,2,1
  --plugin org.openeffects.cpp.gain --param gain=2,2,2,1
  --fill 0.25,0.25,0.25,1 --expect 20,20,1,1,1,1)

# Animation. A parameter type that does not animate takes a keyframe as its
# value.
ofx_host_test(animated-param $<TARGET_FILE:example-Basic>
  --param scale@0=1 --param scale@4=3 --frames 0-4 --fill 0.25,0.25,0.25,1
  --expect 0:5,5,0.25,0.25,0.25,1 --expect 4:5,5,0.75,0.75,0.75,3)
ofx_host_test(sequence $<TARGET_FILE:example-Basic-support>
  --frames 0-2 --param scale@0=1 --param scale@2=3 --fill 0.25,0.25,0.25,1
  --expect 0:4,4,0.25,0.25,0.25,1 --expect 1:4,4,0.5,0.5,0.5,1
  --expect 2:4,4,0.75,0.75,0.75,1)
ofx_host_test(no-animation-ignores-key $<TARGET_FILE:example-ChoiceParams-support>
  --param red_choice@2=1 --frames 0-2 --fill 0.5,0.5,0.5,1
  --expect 0:4,4,0.25,0,0,1 --expect 2:4,4,0.25,0,0,1)

# The multithread suite. The other tests run on its thread pool; these run
# threaded plugins with new threads for each call too. CppGain splits a frame
# into bands only at this size.
foreach(threads pool spawn)
  ofx_host_test(threads-${threads}-cppgain $<TARGET_FILE:example-CppGain>
    --threads ${threads} --size 256x256 --param gain=2,2,2,1
    --fill 0.25,0.25,0.25,1 --expect 5,5,0.5,0.5,0.5,1
    --expect 250,250,0.5,0.5,0.5,1)
endforeach()
ofx_host_test(threads-spawn-basic $<TARGET_FILE:example-Basic>
  --threads spawn --param scale=2 --fill 0.25,0.25,0.25,1
  --expect 5,5,0.5,0.5,0.5,2)
ofx_host_test(threads-spawn-support-sequence $<TARGET_FILE:example-Basic-support>
  --threads spawn --frames 0-2 --param scale@0=1 --param scale@2=3
  --fill 0.25,0.25,0.25,1 --expect 0:4,4,0.25,0.25,0.25,1
  --expect 2:4,4,0.75,0.75,0.75,1)

# Overlay interacts (OFX 1.5 Draw suite): the DrawSuite example's crosshair,
# and CppGain's overlay, written with the openfx-cpp plugin bindings. A change
# to a slaved parameter makes the host redraw the overlay.
ofx_host_test(interact-draw $<TARGET_FILE:example-DrawSuite>
  --size 64x64 --interact --draw --expect-draws >0)
ofx_host_test(interact-pen-drag $<TARGET_FILE:example-DrawSuite>
  --size 64x64 --interact --pen down 32,32 --pen move 40,44 --pen up 40,44
  --draw --expect-draws >0 --expect-param point=40,44)
ofx_host_test(interact-keys-focus $<TARGET_FILE:example-DrawSuite>
  --size 32x32 --interact --focus in --key down Escape --key up Escape
  --focus out --draw --expect-draws >0)
ofx_host_test(interact-cppgain $<TARGET_FILE:example-CppGain>
  --size 32x32 --interact --pen down 16,16 --pen move 20,24 --pen up 20,24
  --draw --expect-draws 3 --expect-param centre=20,24 --param gain=2,2,2,1
  --fill 0.25,0.25,0.25,1 --expect 5,5,0.5,0.5,0.5,1)
ofx_host_test(interact-slaved-param $<TARGET_FILE:example-CppGain>
  --size 32x32 --interact --param centre=8,8 --expect-draws 3)

# The openfx-cpp example plugins, which are built only with C++20: a
# render of each, and a drag of the overlay.
if(TARGET example-gain-with-mask-cpp)
  ofx_host_test(cpp-minimal-plugin $<TARGET_FILE:example-minimal-plugin-cpp>
      --param brightness=2 --fill 0.25,0.25,0.25,1 --expect 3,3,0.5,0.5,0.5,1)
  ofx_host_test(cpp-invert $<TARGET_FILE:example-invert-cpp>
      --tiles 3 --check-tiles --fill 0.25,0.5,0.75,1 --expect 3,3,0.75,0.5,0.25,1)
  ofx_host_test(cpp-invert-premultiplied $<TARGET_FILE:example-invert-cpp>
      --fill 0.25,0.1,0.5,0.5 --expect 3,3,0.25,0.4,0,0.5)
  ofx_host_test(cpp-invert-alpha $<TARGET_FILE:example-invert-cpp>
      --components Alpha --depth Byte --fill 0,0,0,0.25
      --expect 3,3,0.749,0.749,0.749,0.749)
  ofx_host_test(cpp-interlaced-fields $<TARGET_FILE:example-interlaced-fields-cpp>
      --fill 0.25,0.5,0.75,1 --expect 3,3,0.25,0.5,0.75,1)
  ofx_host_test(cpp-noise $<TARGET_FILE:example-noise-generator-cpp>
      --context OfxImageEffectContextGenerator --size 16x16 --tiles 3 --check-tiles
      --expect 4,4,0.1881,0.0271,0.0374,1)
  ofx_host_test(cpp-noise-negative-time $<TARGET_FILE:example-noise-generator-cpp>
      --context OfxImageEffectContextGenerator --time -1500 --size 16x16
      --expect 4,4,0.0105,0.0502,0.0055,1)
  ofx_host_test(cpp-noise-no-input $<TARGET_FILE:example-noise-generator-cpp>
      --context OfxImageEffectContextGeneral --output-components none --size 16x16
      --expect 4,4,0.1881,0.0271,0.0374,1)
  ofx_host_test(cpp-cross-fade $<TARGET_FILE:example-cross-fade-cpp>
      --context OfxImageEffectContextTransition --param Transition=0.25
      --clip SourceTo=fill:1,1,1,1 --fill 0.2,0.2,0.2,1 --expect 4,4,0.4,0.4,0.4,1)
  ofx_host_test(cpp-retimer $<TARGET_FILE:example-retimer-cpp>
      --context OfxImageEffectContextRetimer --param SourceTime=1.5 --frames 0-3
      --fill 0.25,0.5,0.75,1 --expect 4,4,0.25,0.5,0.75,1)
  ofx_host_test(cpp-retimer-holds-last-frame $<TARGET_FILE:example-retimer-cpp>
      --param speed=1.5 --frames 0-3 --fill 0.25,0.5,0.75,1
      --expect 3:4,4,0.25,0.5,0.75,1)
  ofx_host_test(cpp-gain-with-mask $<TARGET_FILE:example-gain-with-mask-cpp>
      --context OfxImageEffectContextGeneral --param scale=2 --clip Mask=fill:0,0,0,0.5
      --fill 0.25,0.25,0.25,1 --expect 5,5,0.375,0.375,0.375,1)
  ofx_host_test(cpp-gain-with-mask-components-off $<TARGET_FILE:example-gain-with-mask-cpp>
      --param scale=2 --param scaleComponents=false --param scaleR=0.5
      --fill 0.25,0.25,0.25,1 --expect 5,5,0.5,0.5,0.5,1)
  ofx_host_test(cpp-gain-with-mask-clamps $<TARGET_FILE:example-gain-with-mask-cpp>
      --depth Byte --param scale=3 --fill 0.5,0.25,0,1 --expect 5,5,1,0.75,0,1)
  ofx_host_test(cpp-gain-with-mask-components $<TARGET_FILE:example-gain-with-mask-cpp>
      --param scale=2 --param scaleR=0.5 --fill 0.25,0.25,0.25,0.5
      --expect 5,5,0.25,0.5,0.5,0.5)
  ofx_host_test(cpp-choice-params $<TARGET_FILE:example-choice-params-cpp>
      --param red_choice=1 --param green_choice=2 --param blue_choice=blue_0.5
      --fill 0.5,1,0.5,1 --expect 4,4,0.25,0.5,0.25,1)
  ofx_host_test(cpp-choice-params-defaults $<TARGET_FILE:example-choice-params-cpp>
      --fill 0.5,0.25,0.75,1 --expect 4,4,0.5,0.25,0.75,1)
  ofx_host_test(cpp-gamma $<TARGET_FILE:example-gamma-and-dot-cpp>
      --plugin org.openeffects.cpp.gamma --param gamma=0.5 --fill 0.5,0.5,0.5,1
      --expect 4,4,0.25,0.25,0.25,1)
  ofx_host_test(cpp-gamma-byte $<TARGET_FILE:example-gamma-and-dot-cpp>
      --plugin org.openeffects.cpp.gamma --depth Byte --param gamma=0.5
      --fill 0.5,0.5,0.5,1 --expect 4,4,0.251,0.251,0.251,1)
  ofx_host_test(cpp-gamma-premultiplied $<TARGET_FILE:example-gamma-and-dot-cpp>
      --plugin org.openeffects.cpp.gamma --param gamma=0.5 --fill 0.25,0.5,0,0.5
      --expect 4,4,0.125,0.5,0,0.5)
  ofx_host_test(cpp-dot $<TARGET_FILE:example-gamma-and-dot-cpp>
      --plugin org.openeffects.cpp.dot
      --context OfxImageEffectContextGenerator --param position=4.5,4.5 --param radius=3
      --param colour=1,0.5,0.25,0.5 --size 16x16 --expect 4,4,0.5,0.25,0.125,0.5)
  ofx_host_test(cpp-dot-clamps $<TARGET_FILE:example-gamma-and-dot-cpp>
      --plugin org.openeffects.cpp.dot
      --context OfxImageEffectContextGenerator --depth Byte --param position=4.5,4.5
      --param radius=3 --param colour=2,-1,3,0.5 --size 16x16 --expect 4,4,1,0,1,0.5)
  ofx_host_test(cpp-dot-render-scale $<TARGET_FILE:example-gamma-and-dot-cpp>
      --plugin org.openeffects.cpp.dot
      --context OfxImageEffectContextGenerator --param position=32,32 --param radius=16
      --render-scale 0.5 --expect 16,16,0.9922,0.9922,0.9922,0.9922
      --expect 23,16,0.1172,0.1172,0.1172,0.1172)
  ofx_host_test(cpp-dot-no-input $<TARGET_FILE:example-gamma-and-dot-cpp>
      --plugin org.openeffects.cpp.dot
      --context OfxImageEffectContextGeneral --output-components none
      --param position=4.5,4.5 --param radius=3 --expect 4,4,1,1,1,1)
  ofx_host_test(cpp-dot-overlay $<TARGET_FILE:example-gamma-and-dot-cpp>
      --plugin org.openeffects.cpp.dot
      --context OfxImageEffectContextGenerator --param position=32,32 --pen down 35,30
      --pen move 45,40 --pen up 45,40 --expect-param position=42,42 --draw
      --expect-draws 2)
  ofx_host_test(cpp-param-behaviour $<TARGET_FILE:example-param-behaviour-cpp>
      --press push --fill 0.25,0.5,0.75,1 --expect 4,4,0.25,0.5,0.75,1)
  ofx_host_test(cpp-param-types $<TARGET_FILE:example-param-types-cpp>
      --fill 0.25,0.5,0.75,1 --expect 4,4,0.25,0.5,0.75,1)
  ofx_host_test(cpp-param-types-generator $<TARGET_FILE:example-param-types-cpp>
      --context OfxImageEffectContextGenerator --output-components none
      --expect 4,4,0,0,0,0)
  ofx_host_test(cpp-gpu-gain $<TARGET_FILE:example-gpu-gain-cpp>
      --param gain=2,1,1 --fill 0.5,0.25,1,1 --size 32x16 --row-padding 16 --origin 3,5
      --tiles 2 --expect 6,8,1,0.25,1,1 --expect 34,20,1,0.25,1,1)
  if(APPLE)
    ofx_host_test(cpp-gpu-gain-metal $<TARGET_FILE:example-gpu-gain-cpp>
        --gpu metal --param gain=2,1,1 --fill 0.5,0.25,1,1 --size 32x16 --row-padding 16
        --origin 3,5 --tiles 2 --expect 6,8,1,0.25,1,1 --expect 34,20,1,0.25,1,1)
    ofx_host_test(cpp-gpu-gain-metal-row-padding $<TARGET_FILE:example-gpu-gain-cpp>
        --gpu metal --row-padding 3 --param gain=2,1,1 --fill 0.5,0.25,1,1
        --expect 6,8,1,0.25,1,1)
  elseif(OFX_SUPPORTS_CUDARENDER AND OFX_TESTHOST_CUDA)
    ofx_host_test(cpp-gpu-gain-cuda $<TARGET_FILE:example-gpu-gain-cpp>
        --gpu cuda --param gain=2,1,1 --fill 0.5,0.25,1,1 --size 32x16 --row-padding 16
        --origin 3,5 --tiles 2 --expect 6,8,1,0.25,1,1 --expect 34,20,1,0.25,1,1)
  endif()
endif()
