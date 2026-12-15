# Chronicle — Skyrim SE/AE chat and activity log
# Copyright (C) 2026 kezc7
# This file is part of Chronicle and is licensed under the GNU GPL, version 3
# or any later version. See LICENSE.

cmake_minimum_required(VERSION 3.23)

set(VCPKG_TARGET_TRIPLET x64-windows-static)
# This repository's x64-windows-static builds the dependencies with the v143 toolset
# (Visual Studio 2022), the compiler build.ps1 loads for Chronicle itself.
set(VCPKG_OVERLAY_TRIPLETS "${CMAKE_CURRENT_LIST_DIR}/triplets" CACHE STRING "")
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(CMAKE_TOOLCHAIN_FILE "$ENV{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake" CACHE FILEPATH "")

project(
    Chronicle
    VERSION 1.4.34
    DESCRIPTION "In-game chatbox and message log for Skyrim SE"
    LANGUAGES CXX
)

option(CHRONICLE_BUILD_TESTS "Build Chronicle regression tests" ON)
# CHRON-40: build.ps1 -Neutral (every release) builds through a drive made for the build.
option(CHRONICLE_NEUTRAL_PATHS "The DLL names its PDB by file name alone" OFF)

# Sources are UTF-8 (translated native phrases contain accented letters).
add_compile_options($<$<CXX_COMPILER_ID:MSVC>:/utf-8>)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION ON)

# Web UI host the DLL talks to. PrismaUI is the release build; Magelight is
# the beta build (pages under Data/Magelight/Chronicle/views). One host per DLL.
set(CHRONICLE_UI_HOST "PrismaUI" CACHE STRING "Web UI host: PrismaUI or Magelight")
set_property(CACHE CHRONICLE_UI_HOST PROPERTY STRINGS PrismaUI Magelight)
if(CHRONICLE_UI_HOST STREQUAL "Magelight")
    set(host_headers src/MagelightUI_API.h)
    set(host_sources src/UiHostMagelight.cpp)
elseif(CHRONICLE_UI_HOST STREQUAL "PrismaUI")
    set(host_headers src/PrismaUI_API.h)
    set(host_sources src/UiHostPrisma.cpp)
else()
    message(FATAL_ERROR "CHRONICLE_UI_HOST must be PrismaUI or Magelight, not '${CHRONICLE_UI_HOST}'")
endif()

set(headers
    src/PCH.h
    src/Chronicle.h
    src/Events.h
    src/MessageBuilder.h
    src/Utf8.h
    src/RuntimePolicy.h
    src/UiHost.h
    ${host_headers}
    src/History.h
    src/HistoryWriter.h
    src/DovahHubModule.h
    src/DovahHub_API.h
    src/SkyrimNet.h
    src/DovahMenuModule.h
    src/DovahMenu_API.h
    src/Api.h
    src/ApiPolicy.h
    src/SelfTest.h
    src/SelfTestPolicy.h
    src/api/Chronicle_API.h
)

set(sources
    src/Plugin.cpp
    src/Chronicle.cpp
    src/Events.cpp
    ${host_sources}
    src/HistoryWriter.cpp
    src/DovahHubModule.cpp
    src/SkyrimNet.cpp
    src/DovahMenuModule.cpp
    src/Api.cpp
    src/SelfTest.cpp
    src/PluginDeclaration.cpp
)

source_group(TREE ${CMAKE_CURRENT_SOURCE_DIR} FILES ${headers} ${sources})

# CHRON-60: CommonLibSSE-NG 7.0.0 (upstream 8b032fa, unmodified) is built from source in
# lib/commonlibsse-ng, a local copy that is not committed. It reads the 1.7.x Address Library
# (format 5) and moves the layouts that shifted in 1.7.99; vcpkg's 3.6.0 did neither.
# Its dependencies (spdlog, fmt, rapidcsv, DirectXTK, DirectXMath) come from vcpkg.
set(COMMONLIB_DIR "${CMAKE_CURRENT_SOURCE_DIR}/lib/commonlibsse-ng")
if(NOT EXISTS "${COMMONLIB_DIR}/include/SKSE/Version.h")
    message(FATAL_ERROR "CommonLibSSE-NG 7.0.0 (8b032fa) is missing from lib/commonlibsse-ng: copy it there (see README, Building)")
endif()
file(READ "${COMMONLIB_DIR}/include/SKSE/Version.h" commonlib_version_header)
if(NOT commonlib_version_header MATCHES "RUNTIME_SSE_1_7_99")
    message(FATAL_ERROR "lib/commonlibsse-ng is older than CommonLibSSE-NG 7.0.0: it can't read Skyrim 1.7.104's Address Library")
endif()
# One DLL for SE, AE and VR, as before. No prebuilt download, no tests, and no patch-safety
# decoder (it would be fetched at configure time); the other suite DLLs build without it too.
set(ENABLE_SKYRIM_SE ON CACHE BOOL "" FORCE)
set(ENABLE_SKYRIM_AE ON CACHE BOOL "" FORCE)
set(ENABLE_SKYRIM_VR ON CACHE BOOL "" FORCE)
set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(SKSE_SUPPORT_PATCH_SAFETY OFF CACHE BOOL "" FORCE)
set(SKSE_SUPPORT_XBYAK OFF CACHE BOOL "" FORCE)
set(COMMONLIB_PREBUILT OFF CACHE BOOL "" FORCE)
add_subdirectory("${COMMONLIB_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/commonlibsse-ng" EXCLUDE_FROM_ALL)

find_package(nlohmann_json CONFIG REQUIRED)
# The tests link spdlog themselves; CommonLib's own find_package is scoped to its folder.
find_package(spdlog CONFIG REQUIRED)

# The plugin's SKSE declaration is src/PluginDeclaration.cpp (vcpkg's helper wrote one before).
add_library(${PROJECT_NAME} SHARED ${headers} ${sources})
# CommonLibSSE-NG 7.0.0's headers bring in <Windows.h> before PCH.h's own defines are read,
# so the DLL target sets them itself (both UI hosts used them already).
target_compile_definitions(${PROJECT_NAME} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
add_library("${PROJECT_NAME}::${PROJECT_NAME}" ALIAS "${PROJECT_NAME}")

target_link_libraries(${PROJECT_NAME} PUBLIC
    CommonLibSSE::CommonLibSSE
    nlohmann_json::nlohmann_json
)

# Single version source: bump VERSION above for every build that is handed out.
target_compile_definitions(${PROJECT_NAME} PRIVATE CHRONICLE_VERSION="${PROJECT_VERSION}")
target_compile_definitions(${PROJECT_NAME} PRIVATE
    CHRONICLE_VERSION_MAJOR=${PROJECT_VERSION_MAJOR}
    CHRONICLE_VERSION_MINOR=${PROJECT_VERSION_MINOR}
    CHRONICLE_VERSION_PATCH=${PROJECT_VERSION_PATCH})
# The DLL's Windows FileVersion/ProductVersion, from the same VERSION.
configure_file(src/version.rc.in "${CMAKE_CURRENT_BINARY_DIR}/version.rc" @ONLY)
target_sources(${PROJECT_NAME} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/version.rc")
# Chronicle_API.h reports which build this is.
target_compile_definitions(${PROJECT_NAME} PRIVATE CHRONICLE_HOST_NAME="${CHRONICLE_UI_HOST}")
if(CHRONICLE_UI_HOST STREQUAL "Magelight")
    target_compile_definitions(${PROJECT_NAME} PRIVATE CHRONICLE_UI_HOST_MAGELIGHT=1)
endif()

if(MSVC)
    add_compile_definitions(_UNICODE)
    target_compile_options(${PROJECT_NAME} PRIVATE /W4 /WX /permissive- /Zc:preprocessor /EHsc)
    # The release zip ships Chronicle.pdb beside the DLL, so crash logs can name Chronicle's
    # functions. /Z7 keeps each object's debug information in the object (no shared PDB
    # server while Ninja compiles in parallel); /DEBUG makes the linker write the PDB, and
    # /OPT:REF and /OPT:ICF keep the optimisations /DEBUG would otherwise turn off.
    target_compile_options(${PROJECT_NAME} PRIVATE $<$<CONFIG:Release>:/Z7>)
    target_link_options(${PROJECT_NAME} PRIVATE $<$<CONFIG:Release>:/DEBUG /OPT:REF /OPT:ICF>)
    # The DLL's debug directory names Chronicle.pdb without the folder it was linked in.
    if(CHRONICLE_NEUTRAL_PATHS)
        target_link_options(${PROJECT_NAME} PRIVATE "/PDBALTPATH:%_PDB%")
    endif()
endif()

target_include_directories(${PROJECT_NAME} PRIVATE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
    $<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/src>
    $<INSTALL_INTERFACE:src>)

if(CHRONICLE_BUILD_TESTS)
    enable_testing()
    add_executable(ChronicleUtf8Tests tests/MessageBuilderTests.cpp)
    target_include_directories(ChronicleUtf8Tests PRIVATE src)
    target_link_libraries(ChronicleUtf8Tests PRIVATE nlohmann_json::nlohmann_json spdlog::spdlog)
    add_test(NAME ChronicleUtf8Tests COMMAND ChronicleUtf8Tests)
    add_executable(ChronicleRuntimeTests tests/RuntimeTests.cpp)
    target_include_directories(ChronicleRuntimeTests PRIVATE src)
    add_test(NAME ChronicleRuntimeTests COMMAND ChronicleRuntimeTests)
    add_executable(ChronicleHistoryTests tests/HistoryTests.cpp)
    target_include_directories(ChronicleHistoryTests PRIVATE src)
    target_link_libraries(ChronicleHistoryTests PRIVATE nlohmann_json::nlohmann_json)
    add_test(NAME ChronicleHistoryTests COMMAND ChronicleHistoryTests)
    add_executable(ChronicleApiTests tests/ApiTests.cpp)
    target_include_directories(ChronicleApiTests PRIVATE src)
    target_link_libraries(ChronicleApiTests PRIVATE nlohmann_json::nlohmann_json)
    add_test(NAME ChronicleApiTests COMMAND ChronicleApiTests)
    add_executable(ChronicleSelfTestTests tests/SelfTestTests.cpp)
    target_include_directories(ChronicleSelfTestTests PRIVATE src)
    target_link_libraries(ChronicleSelfTestTests PRIVATE nlohmann_json::nlohmann_json)
    add_test(NAME ChronicleSelfTestTests COMMAND ChronicleSelfTestTests)
endif()

target_precompile_headers(${PROJECT_NAME} PRIVATE src/PCH.h)

# Copy web UI alongside the DLL after build
add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_SOURCE_DIR}/Data"
        "$<TARGET_FILE_DIR:${PROJECT_NAME}>/Data"
    COMMENT "Copying Data directory to output"
)
if(CHRONICLE_UI_HOST STREQUAL "Magelight")
    # The same page, at the path the Magelight host reads it from.
    add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_SOURCE_DIR}/Data/PrismaUI/views/Chronicle"
            "$<TARGET_FILE_DIR:${PROJECT_NAME}>/Data/Magelight/Chronicle/views"
        COMMENT "Copying the page to Data/Magelight/Chronicle/views"
    )
endif()
