set(OFX_SUPPORT_HEADER_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../Support/include")

set(PLUGINS
	Basic
	ChoiceParams
	ColourSpace
	Custom
	DepthConverter
	Invert
	OpenGL
	Rectangle
	Test
        DrawSuite
	)

foreach(PLUGIN IN LISTS PLUGINS)
	file(GLOB_RECURSE PLUGIN_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/${PLUGIN}/*.cpp")

        set(TGT example-${PLUGIN})
	add_ofx_plugin(${TGT} ${PLUGIN})
	target_sources(${TGT} PUBLIC ${PLUGIN_SOURCES})
	target_link_libraries(${TGT} ${CONAN_LIBS})
	target_include_directories(${TGT} PUBLIC ${OFX_HEADER_DIR} ${OFX_SUPPORT_HEADER_DIR})
        if (OFX_SUPPORTS_OPENCLRENDER)
          target_link_libraries(${TGT} PRIVATE OpenCL::Headers OpenCL::OpenCL)
        endif()
endforeach()

target_link_libraries(example-OpenGL PRIVATE opengl::opengl)
target_link_libraries(example-Custom PRIVATE opengl::opengl)
target_link_libraries(example-ColourSpace PRIVATE cimg::cimg)
target_link_libraries(example-ColourSpace PRIVATE spdlog::spdlog_header_only)

# Plugins written with the openfx-cpp bindings, built at C++20 for std::span.
if(cxx_std_20 IN_LIST CMAKE_CXX_COMPILE_FEATURES)
	foreach(PLUGIN IN ITEMS CppGain TestProps)
		file(GLOB_RECURSE PLUGIN_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/${PLUGIN}/*.cpp")
		set(TGT example-${PLUGIN})
		add_ofx_plugin(${TGT} ${PLUGIN})
		target_sources(${TGT} PRIVATE ${PLUGIN_SOURCES})
		target_link_libraries(${TGT} PRIVATE OpenFX::openfx-cpp)
		target_compile_features(${TGT} PRIVATE cxx_std_20)
	endforeach()
	# CppGain's Metal render.
	if(APPLE)
		target_sources(example-CppGain PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/CppGain/metal.mm")
		set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/CppGain/metal.mm"
			PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
		target_link_libraries(example-CppGain PRIVATE "-framework Metal" "-framework Foundation")
	endif()
	# TestProps also compiles the host-specific-props example header, and reads
	# the test configuration through TestHost/include/ofxtest.
	target_include_directories(example-TestProps PRIVATE
		"${PROJECT_SOURCE_DIR}/openfx-cpp/examples/host-specific-props"
		"${PROJECT_SOURCE_DIR}/TestHost/include")
else()
	message(STATUS "Examples: the compiler has no C++20, skipping CppGain and TestProps")
endif()
