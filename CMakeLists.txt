cmake_minimum_required(VERSION 3.25)

# QUADRANT2: Max for Live multi-effects device on Lemus's QuadraVerb 2 emulation.
# Builds the quadrant2~ external (.mxo on macOS, .mxe64 on Windows) into ./externals, or the engine
# tests (-DQUAD_TESTS=ON, any platform).

set(CMAKE_OSX_ARCHITECTURES "x86_64;arm64" CACHE STRING "macOS architectures")
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")
option(QUAD_TESTS "Build the engine tests instead of the Max external" OFF)
file(STRINGS VERSION QUAD_VERSION)

set(QV2 "${CMAKE_CURRENT_SOURCE_DIR}/third_party/lemus/qv2/core")
set(QUAD_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/engine/Engine.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/engine/Library.cpp"
	"${QV2}/i8031.cpp" "${QV2}/board.cpp" "${QV2}/dsp1.cpp" "${QV2}/unit.cpp")
set(QUAD_INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/engine" "${CMAKE_CURRENT_SOURCE_DIR}/third_party/lemus")

if(QUAD_TESTS)
	project(Quadrant2Tests C CXX)
	set(CMAKE_CXX_STANDARD 17)
	set(CMAKE_CXX_STANDARD_REQUIRED ON)
	find_package(Threads REQUIRED)
	add_executable(engine_test tests/engine_test.cpp ${QUAD_SOURCES})
	target_include_directories(engine_test PRIVATE ${QUAD_INCLUDES})
	target_link_libraries(engine_test PRIVATE Threads::Threads)
	return()
endif()

set(C74_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/externals")
add_subdirectory(third_party/max-sdk-base)
project(Quadrant2 C CXX)
add_subdirectory(source/quadrant2~)
