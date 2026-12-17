#===--- CMakeLists.txt - lms ----------------------------------------------===#
# Part of luau-mechanical-sympathy (lms).
#===-----------------------------------------------------------------------===#

cmake_minimum_required(VERSION 3.16)
project(lms VERSION 1.8.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(LMS_LUAU_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/.luau" CACHE PATH
		"Luau source checkout (tested with tag 0.750)")

#===-----------------------------------------------------------------------===#
# Luau
#===-----------------------------------------------------------------------===#

set(LUAU_BUILD_CLI OFF CACHE BOOL "" FORCE)
set(LUAU_BUILD_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory("${LMS_LUAU_SOURCE}" luau EXCLUDE_FROM_ALL)

# The Luau tag lms reports and checks the model against: the checkout's tag, or LMS_LUAU_TAG when set.
set(LMS_LUAU_TAG "" CACHE STRING "Luau tag of LMS_LUAU_SOURCE (detected with git when empty)")
set(LMS_LUAU_TAG_BUILT "${LMS_LUAU_TAG}")
if(NOT LMS_LUAU_TAG_BUILT)
	execute_process(
		COMMAND git -C "${LMS_LUAU_SOURCE}" describe --tags --exact-match
		OUTPUT_VARIABLE LMS_LUAU_TAG_BUILT
		OUTPUT_STRIP_TRAILING_WHITESPACE
		ERROR_QUIET)
endif()
if(NOT LMS_LUAU_TAG_BUILT)
	set(LMS_LUAU_TAG_BUILT "unknown")
endif()
message(STATUS "lms ${PROJECT_VERSION} with Luau ${LMS_LUAU_TAG_BUILT}")

#===-----------------------------------------------------------------------===#
# Embedded data
#===-----------------------------------------------------------------------===#

set(LMS_MODEL "${CMAKE_CURRENT_SOURCE_DIR}/data/model.json")
set(LMS_FLAGS "${CMAKE_CURRENT_SOURCE_DIR}/data/flags.json")
set(LMS_ANCHORS "${CMAKE_CURRENT_SOURCE_DIR}/data/anchors.json")
set(LMS_MOCK "${CMAKE_CURRENT_SOURCE_DIR}/mock/roblox_mock.luau")
set(LMS_API "${CMAKE_CURRENT_SOURCE_DIR}/data/api.json")
set(LMS_EMBEDDED "${CMAKE_CURRENT_BINARY_DIR}/Embedded.cpp")
set(LMS_BYTECODE_H "${LMS_LUAU_SOURCE}/Common/include/Luau/Bytecode.h")
set(LMS_BUILTINS "${CMAKE_CURRENT_BINARY_DIR}/BuiltinNames.cpp")

add_custom_command(
	OUTPUT "${LMS_EMBEDDED}"
	COMMAND "${CMAKE_COMMAND}" -DMODEL=${LMS_MODEL} -DFLAGS=${LMS_FLAGS} -DANCHORS=${LMS_ANCHORS} -DMOCK=${LMS_MOCK} -DAPI=${LMS_API} -DOUTPUT=${LMS_EMBEDDED}
					-P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/Embed.cmake"
	DEPENDS "${LMS_MODEL}" "${LMS_FLAGS}" "${LMS_ANCHORS}" "${LMS_MOCK}" "${LMS_API}" "${CMAKE_CURRENT_SOURCE_DIR}/cmake/Embed.cmake"
	VERBATIM)

# Builtin function names, read from the Luau checkout so they follow its version.
add_custom_command(
	OUTPUT "${LMS_BUILTINS}"
	COMMAND "${CMAKE_COMMAND}" -DBYTECODE_H=${LMS_BYTECODE_H} -DOUTPUT=${LMS_BUILTINS}
					-P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/Builtins.cmake"
	DEPENDS "${LMS_BYTECODE_H}" "${CMAKE_CURRENT_SOURCE_DIR}/cmake/Builtins.cmake"
	VERBATIM)

#===-----------------------------------------------------------------------===#
# lms
#===-----------------------------------------------------------------------===#

add_executable(lms
	src/Main.cpp
	src/Anchors.cpp
	src/Bytecode.cpp
	src/Flags.cpp
	src/Json.cpp
	src/Mcp.cpp
	src/McpTools.cpp
	src/Model.cpp
	src/Project.cpp
	src/Provenance.cpp
	src/Remote.cpp
	src/Report.cpp
	src/Rewrite.cpp
	src/RobloxApi.cpp
	src/Runtime.cpp
	src/Score.cpp
	src/Simulator.cpp
	src/Solutions.cpp
	src/Static.cpp
	src/StaticCommand.cpp
	src/StaticRules.cpp
	src/Stockfish.cpp
	src/StockfishCommand.cpp
	src/Syntax.cpp
	src/Update.cpp
	src/Verdict.cpp
	"${LMS_EMBEDDED}"
	"${LMS_BUILTINS}")

target_include_directories(lms PRIVATE src "${LMS_LUAU_SOURCE}/VM/src")
target_link_libraries(lms PRIVATE Luau.Compiler Luau.VM)
target_compile_definitions(lms PRIVATE LMS_VERSION="${PROJECT_VERSION}" LMS_LUAU_TAG="${LMS_LUAU_TAG_BUILT}")

if(MINGW)
	target_link_options(lms PRIVATE -static)
endif()
if(MSVC)
	set_property(TARGET lms PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
endif()