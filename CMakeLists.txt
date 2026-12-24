# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.22)

project(haldx VERSION 0.1.0 LANGUAGES C CXX)

include(GNUInstallDirs)
include(cmake/HaldxWarnings.cmake)

option(HALD_X_BUILD_TESTS "Build the unit tests" ON)
option(HALD_X_BUILD_DEMO "Build the demo cartridge" ON)
option(HALD_X_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
option(HALD_X_ENABLE_SANITIZERS "Enable AddressSanitizer and UBSan (GCC/Clang)" OFF)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_C_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)
set(CMAKE_BUILD_RPATH_USE_ORIGIN ON)

if(APPLE)
    set(CMAKE_INSTALL_RPATH "@loader_path/../${CMAKE_INSTALL_LIBDIR}")
elseif(UNIX)
    set(CMAKE_INSTALL_RPATH "$ORIGIN/../${CMAKE_INSTALL_LIBDIR}")
endif()

if(HALD_X_ENABLE_SANITIZERS AND NOT MSVC)
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
endif()

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/include/haldx/version.h.in"
    "${CMAKE_CURRENT_BINARY_DIR}/include/haldx/version.h"
    @ONLY
)

add_library(haldx SHARED
    src/core/cartridge.cpp
    src/core/cartridge_manifest.cpp
    src/core/context.cpp
    src/core/diag.cpp
    src/core/dynamic_library.cpp
    src/core/log.cpp
    src/gfx/null_gfx.cpp
)

target_include_directories(haldx
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_compile_definitions(haldx PRIVATE HALD_X_BUILDING)
target_link_libraries(haldx PRIVATE ${CMAKE_DL_LIBS})

set_target_properties(haldx PROPERTIES
    VERSION ${PROJECT_VERSION}
    SOVERSION 0
)

haldx_set_warnings(haldx)

add_library(haldx::haldx ALIAS haldx)

# ── Reusable port kit ───────────────────────────────────────────────────────
# Generic pieces every cartridge would otherwise copy: configuration parsing
# and the PCM mixer / SDL3 output. Game-specific keys, voices and HLE stay in
# the cartridge.
find_package(Threads REQUIRED)
add_library(haldx_port STATIC
    src/port/config.cpp
    src/port/audio_watchdog.cpp
    src/port/performance_tuner.cpp
)
target_include_directories(haldx_port
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
target_link_libraries(haldx_port PUBLIC haldx::haldx PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
haldx_set_warnings(haldx_port)
add_library(haldx::port ALIAS haldx_port)

find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
    pkg_check_modules(HALD_SDL3 QUIET sdl3)
endif()
if(NOT HALD_SDL3_FOUND)
    # Windows and vcpkg installations usually provide SDL3Config.cmake instead
    # of a pkg-config file.
    find_package(SDL3 CONFIG QUIET)
    if(SDL3_FOUND)
        set(HALD_SDL3_FOUND TRUE)
        set(HALD_SDL3_INCLUDE_DIRS "")
        set(HALD_SDL3_LIBRARY_DIRS "")
        set(HALD_SDL3_LIBRARIES SDL3::SDL3)
    endif()
endif()
if(HALD_SDL3_FOUND)
    add_library(haldx_port_sdl STATIC
        src/port/sdl_audio.cpp
    )
    target_include_directories(haldx_port_sdl
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
        PRIVATE ${HALD_SDL3_INCLUDE_DIRS}
    )
    target_link_directories(haldx_port_sdl PUBLIC ${HALD_SDL3_LIBRARY_DIRS})
    target_link_libraries(haldx_port_sdl PUBLIC haldx_port ${HALD_SDL3_LIBRARIES})
    haldx_set_warnings(haldx_port_sdl)
    add_library(haldx::port_sdl ALIAS haldx_port_sdl)
    message(STATUS "haldx: SDL3 audio port target enabled")
endif()

set(HALD_X_DXVK_INCLUDE_DIR "" CACHE PATH "DXVK Native include directory (for the generic D3D9 player bridge)")
if(UNIX AND NOT APPLE AND HALD_X_DXVK_INCLUDE_DIR AND EXISTS "${HALD_X_DXVK_INCLUDE_DIR}/d3d9.h")
    add_library(haldx_d3d9 STATIC
        src/d3d9/d3d9_bridge.cpp
        src/platform/linux/dxvk_window.cpp
        src/platform/linux/d3d9_platform.cpp
    )
    target_include_directories(haldx_d3d9
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
        PRIVATE
            "${HALD_X_DXVK_INCLUDE_DIR}"
            "${CMAKE_CURRENT_SOURCE_DIR}/src"
    )
    target_link_libraries(haldx_d3d9 PUBLIC haldx::haldx PRIVATE ${CMAKE_DL_LIBS})
    target_compile_definitions(haldx_d3d9 PRIVATE HALD_X_D3D9_BACKEND=1)
    target_compile_options(haldx_d3d9 PRIVATE -Wno-unused-parameter -Wno-missing-field-initializers -Wno-sign-compare)
    add_library(haldx::d3d9 ALIAS haldx_d3d9)
    set_target_properties(haldx_d3d9 PROPERTIES EXPORT_NAME d3d9)
    install(TARGETS haldx_d3d9
        EXPORT haldxTargets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
    )
    if(HALD_SDL3_FOUND)
        add_library(haldx_sdl3_host STATIC
            src/platform/linux/sdl3_host.cpp
        )
        target_include_directories(haldx_sdl3_host
            PUBLIC
                $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
                $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
                ${HALD_SDL3_INCLUDE_DIRS}
            PRIVATE
                "${CMAKE_CURRENT_SOURCE_DIR}/src"
        )
        target_link_libraries(haldx_sdl3_host
            PUBLIC haldx::d3d9 haldx::port ${HALD_SDL3_LIBRARIES}
        )
        target_compile_options(haldx_sdl3_host PRIVATE -Wno-unused-parameter -Wno-missing-field-initializers)
        add_library(haldx::sdl3_host ALIAS haldx_sdl3_host)
        set_target_properties(haldx_sdl3_host PROPERTIES EXPORT_NAME sdl3_host)
        install(TARGETS haldx_sdl3_host
            EXPORT haldxTargets
            ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
            INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
        )
        message(STATUS "haldx: generic SDL3 host kit enabled")
    else()
        message(STATUS "haldx: generic SDL3 host kit skipped (SDL3 not found)")
    endif()
    message(STATUS "haldx: generic D3D9 player bridge enabled (${HALD_X_DXVK_INCLUDE_DIR})")
else()
    message(STATUS "haldx: generic D3D9 player bridge skipped (set HALD_X_DXVK_INCLUDE_DIR to DXVK Native headers)")
endif()

add_subdirectory(apps/console)

if(HALD_X_BUILD_DEMO)
    add_subdirectory(games/demo)
endif()

if(HALD_X_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

install(TARGETS haldx haldx_port
    EXPORT haldxTargets
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
)
if(TARGET haldx_port_sdl)
    install(TARGETS haldx_port_sdl
        EXPORT haldxTargets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
    )
endif()

install(DIRECTORY include/haldx
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
    FILES_MATCHING
        PATTERN "*.h"
        PATTERN "*.inc"
)

install(FILES "${CMAKE_CURRENT_BINARY_DIR}/include/haldx/version.h"
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/haldx
)

install(PROGRAMS
    tools/lift/haldx_lift.py
    tools/lift/normalize_exe.py
    tools/lift/run_lift.py
    DESTINATION ${CMAKE_INSTALL_DATADIR}/haldx/tools/lift
)
install(DIRECTORY patches/pcrecomp
    DESTINATION ${CMAKE_INSTALL_DATADIR}/haldx/patches
)

include(CMakePackageConfigHelpers)

configure_package_config_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/haldxConfig.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/haldxConfig.cmake"
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/haldx
)

write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/haldxConfigVersion.cmake"
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion
)

install(EXPORT haldxTargets
    NAMESPACE haldx::
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/haldx
)

install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/haldxConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/haldxConfigVersion.cmake"
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/haldx
)

message(STATUS "haldx ${PROJECT_VERSION}: C++20 + C11, C ABI version 1")
