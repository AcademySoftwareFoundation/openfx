set(OFX_HOSTSUPPORT_HEADER_DIR "${CMAKE_CURRENT_SOURCE_DIR}/include")
set(OFX_HOSTSUPPORT_LIBRARY_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src")

file(GLOB_RECURSE OFX_HOSTSUPPORT_HEADER_FILES "${OFX_HOSTSUPPORT_HEADER_DIR}/*.h")
file(GLOB_RECURSE OFX_HOSTSUPPORT_LIBRARY_FILES "${OFX_HOSTSUPPORT_LIBRARY_DIR}/*.cpp")

add_library(OfxHost STATIC
	${OFX_HEADER_FILES}
	${OFX_HOSTSUPPORT_HEADER_FILES}
	${OFX_HOSTSUPPORT_LIBRARY_FILES})

set_target_properties(OfxHost PROPERTIES LINKER_LANGUAGE CXX)
if(NOT MSVC)
	set_target_properties(OfxHost PROPERTIES COMPILE_FLAGS "-fPIC")
endif()

target_compile_features(OfxHost PUBLIC cxx_std_17)
# OFX_SUPPORTS_OPENGLRENDER changes the layout of HostSupport's classes, so
# the code that uses this library must be compiled with it too.
if(OFX_SUPPORTS_OPENGLRENDER)
	target_compile_definitions(OfxHost PUBLIC OFX_SUPPORTS_OPENGLRENDER)
endif()
# Conan's expat package defines expat::expat; CMake's FindEXPAT, which finds
# an expat installed on the system, defines EXPAT::EXPAT.
if(TARGET expat::expat)
	target_link_libraries(OfxHost PUBLIC expat::expat)
else()
	target_link_libraries(OfxHost PUBLIC EXPAT::EXPAT)
endif()
# ofxhBinary.cpp loads the plug-ins with dlopen(), which is in libdl on
# glibc before 2.34 (CMAKE_DL_LIBS is empty where no library is needed).
target_link_libraries(OfxHost PUBLIC ${CMAKE_DL_LIBS})

target_include_directories(OfxHost PUBLIC
	${OFX_HEADER_DIR}
	${OFX_HOSTSUPPORT_HEADER_DIR}
	${expat_INCLUDE_DIR})
