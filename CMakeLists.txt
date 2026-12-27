cmake_minimum_required(VERSION 3.24)

# Must be set before project() so MSVC uses static /MT CRT everywhere.
if(NOT DEFINED CMAKE_MSVC_RUNTIME_LIBRARY)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

project(MouseClickRecorder LANGUAGES C CXX)

if(NOT WIN32)
    message(FATAL_ERROR "MouseClickRecorder targets Windows (Win32 x64) natively or via MinGW-w64 cross-compilation.")
endif()
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "MouseClickRecorder requires a 64-bit (x64) target.")
endif()
if(NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|amd64|x86_64|X86_64)$"
   AND NOT CMAKE_GENERATOR_PLATFORM STREQUAL "x64"
   AND NOT CMAKE_VS_PLATFORM_NAME STREQUAL "x64")
    message(FATAL_ERROR "MouseClickRecorder targets x64 only (detected processor: '${CMAKE_SYSTEM_PROCESSOR}').")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

option(MCR_BUILD_TESTS "Build native unit, integration, and UI smoke tests" ON)
set(SQLITE_AMALGAMATION_DIR "" CACHE PATH "Optional path to an explicitly supplied official SQLite amalgamation directory")
set(SQLITE_AMALGAMATION_ZIP "" CACHE FILEPATH "Optional path to a local official SQLite amalgamation zip (SHA-256 verified)")

# ---------------------------------------------------------------------------
# Official SQLite3 Amalgamation (pinned URL + SHA-256 hash)
# ---------------------------------------------------------------------------
set(MCR_SQLITE_VERSION "3490100")
set(MCR_SQLITE_URL "https://www.sqlite.org/2025/sqlite-amalgamation-${MCR_SQLITE_VERSION}.zip")
set(MCR_SQLITE_SHA256 "6cebd1d8403fc58c30e93939b246f3e6e58d0765a5cd50546f16c00fd805d2c3")

if(SQLITE_AMALGAMATION_DIR)
    if(NOT EXISTS "${SQLITE_AMALGAMATION_DIR}/sqlite3.c")
        message(FATAL_ERROR "SQLITE_AMALGAMATION_DIR does not contain sqlite3.c: ${SQLITE_AMALGAMATION_DIR}")
    endif()
    set(MCR_SQLITE_SRC_DIR "${SQLITE_AMALGAMATION_DIR}")
else()
    include(FetchContent)
    set(MCR_SQLITE_FETCH_URL "${MCR_SQLITE_URL}")
    if(SQLITE_AMALGAMATION_ZIP)
        if(NOT EXISTS "${SQLITE_AMALGAMATION_ZIP}")
            message(FATAL_ERROR "SQLITE_AMALGAMATION_ZIP not found: ${SQLITE_AMALGAMATION_ZIP}")
        endif()
        set(MCR_SQLITE_FETCH_URL "${SQLITE_AMALGAMATION_ZIP}")
    elseif(EXISTS "${CMAKE_SOURCE_DIR}/build/_deps/sqlite-amalgamation-${MCR_SQLITE_VERSION}.zip")
        set(MCR_SQLITE_FETCH_URL "${CMAKE_SOURCE_DIR}/build/_deps/sqlite-amalgamation-${MCR_SQLITE_VERSION}.zip")
    endif()
    FetchContent_Declare(
        sqlite3_amalgamation
        URL "${MCR_SQLITE_FETCH_URL}"
        URL_HASH "SHA256=${MCR_SQLITE_SHA256}"
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    FetchContent_MakeAvailable(sqlite3_amalgamation)
    set(MCR_SQLITE_SRC_DIR "${sqlite3_amalgamation_SOURCE_DIR}")
endif()

message(STATUS "Using SQLite amalgamation from: ${MCR_SQLITE_SRC_DIR}")

add_library(sqlite3_static STATIC "${MCR_SQLITE_SRC_DIR}/sqlite3.c")
target_include_directories(sqlite3_static PUBLIC "${MCR_SQLITE_SRC_DIR}")
target_compile_definitions(sqlite3_static PRIVATE
    SQLITE_THREADSAFE=1
    SQLITE_DEFAULT_WAL_SYNCHRONOUS=1
    SQLITE_OMIT_LOAD_EXTENSION=1
    SQLITE_OMIT_DEPRECATED=1
    SQLITE_OMIT_PROGRESS_CALLBACK=1
    SQLITE_USE_URI=0
    SQLITE_ENABLE_COLUMN_METADATA=0
    SQLITE_TEMP_STORE=2
    _CRT_SECURE_NO_WARNINGS
)
if(MSVC)
    target_compile_options(sqlite3_static PRIVATE /W0 /utf-8)
else()
    target_compile_options(sqlite3_static PRIVATE -w)
endif()

# ---------------------------------------------------------------------------
# Common compiler definitions & flags
# ---------------------------------------------------------------------------
add_library(mcr_warnings INTERFACE)
target_compile_definitions(mcr_warnings INTERFACE
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    WINVER=0x0A00
    _WIN32_WINNT=0x0A00
    NTDDI_VERSION=0x0A000008
)
if(MSVC)
    target_compile_options(mcr_warnings INTERFACE /W4 /permissive- /utf-8 /EHsc /Zc:__cplusplus $<$<CONFIG:Release>:/GL>)
else()
    target_compile_options(mcr_warnings INTERFACE -Wall -Wextra -Wpedantic -Wno-missing-field-initializers)
endif()

set(MCR_STATIC_LINK_OPTIONS "")
if(MINGW)
    list(APPEND MCR_STATIC_LINK_OPTIONS
        -static
        -static-libgcc
        -static-libstdc++
    )
endif()

# ---------------------------------------------------------------------------
# Pure Core domain library (zero Win32 UI / SQLite coupling)
# ---------------------------------------------------------------------------
add_library(mcr_core STATIC
    src/core/key_name_resolver.cpp
    src/core/counter_engine.cpp
    src/core/chart_aggregator.cpp
    src/core/csv_history_service.cpp
    src/core/json_settings.cpp
)
target_include_directories(mcr_core PUBLIC src)
target_link_libraries(mcr_core PRIVATE mcr_warnings)

# ---------------------------------------------------------------------------
# Infrastructure library (SQLite, hooks, worker, settings, logger, startup)
# ---------------------------------------------------------------------------
add_library(mcr_infra STATIC
    src/infra/app_logger.cpp
    src/infra/settings_store.cpp
    src/infra/sqlite_stats_repository.cpp
    src/infra/persistence_worker.cpp
    src/infra/global_input_hook_service.cpp
    src/infra/startup_manager.cpp
    src/infra/single_instance_guard.cpp
)
target_include_directories(mcr_infra PUBLIC src)
target_link_libraries(mcr_infra
    PUBLIC mcr_core sqlite3_static
    PRIVATE mcr_warnings user32 kernel32 advapi32 wtsapi32
)

# ---------------------------------------------------------------------------
# Native Direct2D / DirectWrite / Win32 UI library
# ---------------------------------------------------------------------------
add_library(mcr_ui STATIC
    src/ui/localization.cpp
    src/ui/theme.cpp
    src/ui/renderer.cpp
    src/ui/main_window.cpp
    src/ui/tray_controller.cpp
)
target_include_directories(mcr_ui PUBLIC src)
target_link_libraries(mcr_ui
    PUBLIC mcr_infra
    PRIVATE
        mcr_warnings
        user32 gdi32 shell32 comdlg32 comctl32 advapi32
        ole32 uuid d2d1 dwrite windowscodecs dwmapi uxtheme wtsapi32
)

# ---------------------------------------------------------------------------
# Main application executable (single portable static exe)
# ---------------------------------------------------------------------------
set(MCR_APP_ICON_PATH "${CMAKE_SOURCE_DIR}/ico/mouse.ico")
configure_file(
    "${CMAKE_SOURCE_DIR}/src/resources/app.rc.in"
    "${CMAKE_BINARY_DIR}/generated/app.rc"
    @ONLY
)

add_executable(MouseClickRecorder WIN32
    src/main.cpp
    "${CMAKE_BINARY_DIR}/generated/app.rc"
)
target_include_directories(MouseClickRecorder PRIVATE src src/resources "${CMAKE_SOURCE_DIR}/src/resources")
target_link_libraries(MouseClickRecorder PRIVATE mcr_ui mcr_warnings)

if(MINGW)
    target_link_options(MouseClickRecorder PRIVATE -municode -mwindows ${MCR_STATIC_LINK_OPTIONS})
    if(CMAKE_BUILD_TYPE STREQUAL "Release")
        target_link_options(MouseClickRecorder PRIVATE -s)
    endif()
elseif(MSVC)
    target_link_options(MouseClickRecorder PRIVATE /SUBSYSTEM:WINDOWS /MANIFEST:NO $<$<CONFIG:Release>:/LTCG>)
endif()

# ---------------------------------------------------------------------------
# Native unit, integration, and isolated UI smoke tests
# ---------------------------------------------------------------------------
if(MCR_BUILD_TESTS)
    enable_testing()
    add_executable(MouseClickRecorderTests
        tests/test_main.cpp
        tests/test_core.cpp
        tests/test_sqlite_infra.cpp
        tests/test_ui_smoke.cpp
    )
    target_include_directories(MouseClickRecorderTests PRIVATE src tests)
    target_link_libraries(MouseClickRecorderTests PRIVATE
        mcr_ui mcr_warnings
        user32 gdi32 ole32 uuid windowscodecs d2d1 dwrite
    )
    if(MINGW)
        target_link_options(MouseClickRecorderTests PRIVATE -municode -mconsole ${MCR_STATIC_LINK_OPTIONS})
    elseif(MSVC)
        target_link_options(MouseClickRecorderTests PRIVATE /SUBSYSTEM:CONSOLE $<$<CONFIG:Release>:/LTCG>)
    endif()

    add_test(NAME MouseClickRecorderTests COMMAND MouseClickRecorderTests)
endif()
