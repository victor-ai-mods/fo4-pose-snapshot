cmake_minimum_required(VERSION 3.21)

project(
	PoseSnapshot
	VERSION 1.2.0
	LANGUAGES CXX
)

if("${PROJECT_SOURCE_DIR}" STREQUAL "${PROJECT_BINARY_DIR}")
	message(FATAL_ERROR "in-source builds are not allowed")
endif()

# Static CRT: no dependency on the installed VC++ redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Game 1.10.163 only. CommonLibF4 = the Nearest Quest Tracker submodule (victor-ai-mods fork), not a second clone.
set(COMMONLIBF4_DIR "${PROJECT_SOURCE_DIR}/../fo4-nearest-quest-tracker/f4se_plugin/extern/CommonLibF4/CommonLibF4"
	CACHE PATH "CommonLibF4 sources (alandtse layout)")
set(ENABLE_FALLOUT_F4 ON CACHE BOOL "" FORCE)
set(ENABLE_FALLOUT_NG ON CACHE BOOL "" FORCE)
set(ENABLE_FALLOUT_VR OFF CACHE BOOL "" FORCE)
add_subdirectory("${COMMONLIBF4_DIR}" CommonLibF4 EXCLUDE_FROM_ALL)

configure_file(
	cmake/Version.h.in
	"${CMAKE_CURRENT_BINARY_DIR}/include/Version.h"
	@ONLY
)

add_library(
	"${PROJECT_NAME}"
	SHARED
	src/main.cpp
	src/Snapshot.cpp
)

target_compile_features("${PROJECT_NAME}" PRIVATE cxx_std_23)
target_include_directories(
	"${PROJECT_NAME}"
	PRIVATE
	"${CMAKE_CURRENT_BINARY_DIR}/include"
	src
)
target_precompile_headers("${PROJECT_NAME}" PRIVATE src/PCH.h)
target_link_libraries("${PROJECT_NAME}" PRIVATE CommonLibF4::CommonLibF4)

if(MSVC)
	target_compile_options("${PROJECT_NAME}" PRIVATE /W4 /utf-8 /Zc:preprocessor)
	target_link_options(
		"${PROJECT_NAME}"
		PRIVATE
		"$<$<CONFIG:Release>:/DEBUG:FULL;/OPT:REF;/OPT:ICF>"
	)
endif()
