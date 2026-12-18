cmake_minimum_required (VERSION 3.22)

# ---------------------------------------------------------------------------
# macOS: build one Universal binary (Apple Silicon + Intel) by default.
# These cache variables are ignored on Windows and Linux.
# ---------------------------------------------------------------------------
if (NOT DEFINED CMAKE_OSX_ARCHITECTURES)
    set (CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "macOS architectures")
endif ()
if (NOT DEFINED CMAKE_OSX_DEPLOYMENT_TARGET)
    set (CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING "Minimum macOS version")
endif ()

project (MONOLITH VERSION 0.12.1 LANGUAGES C CXX)

set (CMAKE_CXX_STANDARD 20)
set (CMAKE_CXX_STANDARD_REQUIRED ON)
set (CMAKE_CXX_EXTENSIONS OFF)
set (CMAKE_POSITION_INDEPENDENT_CODE ON)

option (MONOLITH_BUILD_PLUGIN "Build the JUCE plugin (AU/VST3/Standalone)" ON)
option (MONOLITH_BUILD_TESTS  "Build the DSP test suite" ON)
option (MONOLITH_BUILD_TOOLS  "Build render_cli (headless renderer)" ON)

set (MONOLITH_JUCE_TAG "9.0.5" CACHE STRING "JUCE git tag to download")
set (MONOLITH_JUCE_PATH "" CACHE PATH "Use a local JUCE checkout instead of downloading")

# Same warnings everywhere; no fast-math in the DSP core (keeps renders deterministic).
if (MSVC)
    set (MONOLITH_WARNINGS /W4 /permissive-)
else ()
    set (MONOLITH_WARNINGS -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wno-sign-conversion)
endif ()

# ---------------------------------------------------------------------------
# Platform-independent layers (no JUCE, no OS API)
# ---------------------------------------------------------------------------
add_subdirectory (Core)
add_subdirectory (Engines/Matter)
add_subdirectory (Engines/Events)
add_subdirectory (Engines/Analog)
add_subdirectory (Engines/Sample)
add_subdirectory (Engines/SuperSaw)

if (MONOLITH_BUILD_TESTS)
    enable_testing ()
    add_subdirectory (Tests)
endif ()

if (MONOLITH_BUILD_TOOLS)
    add_subdirectory (Tools/render_cli)
endif ()

# ---------------------------------------------------------------------------
# Plugin layer (JUCE) — the only place with format or OS specific code
# ---------------------------------------------------------------------------
if (MONOLITH_BUILD_PLUGIN)
    if (MONOLITH_JUCE_PATH)
        add_subdirectory ("${MONOLITH_JUCE_PATH}" "${CMAKE_BINARY_DIR}/JUCE")
    else ()
        include (FetchContent)
        FetchContent_Declare (JUCE
            GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
            GIT_TAG        ${MONOLITH_JUCE_TAG}
            GIT_SHALLOW    TRUE)
        FetchContent_MakeAvailable (JUCE)
    endif ()

    add_subdirectory (Plugin)
endif ()
