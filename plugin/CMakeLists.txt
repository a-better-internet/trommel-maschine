cmake_minimum_required (VERSION 3.22)

# Universal binary on macOS (Apple Silicon + Intel)
if (APPLE AND NOT CMAKE_OSX_ARCHITECTURES)
    set (CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "" FORCE)
endif()
set (CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")

project (TrommelMaschine VERSION 1.0.0 LANGUAGES C CXX)

set (CMAKE_CXX_STANDARD 20)
set (CMAKE_CXX_STANDARD_REQUIRED ON)

option (TM_BUILD_PLUGIN "Build the JUCE plugin (AU / VST3 / Standalone)" ON)
option (TM_BUILD_TESTS "Build the parity and safety tests" ON)
option (TM_SANITIZE "Build core + tests with ASan/UBSan" OFF)

# ---- core: pure C++ (no JUCE) — sequencer, sounds, DSP engine ----
add_library (tm_core STATIC
    core/Sequencer.cpp
    core/Sounds.cpp)
target_include_directories (tm_core PUBLIC core)
set_target_properties (tm_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
if (NOT MSVC)
    target_compile_options (tm_core PRIVATE -Wall -Wextra -ffp-contract=off)
endif()
if (TM_SANITIZE)
    target_compile_options (tm_core PUBLIC -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options (tm_core PUBLIC -fsanitize=address,undefined)
endif()

if (TM_BUILD_TESTS)
    enable_testing()
    add_executable (tm_note_parity tests/NoteParityTest.cpp)
    target_link_libraries (tm_note_parity PRIVATE tm_core)
    target_compile_definitions (tm_note_parity PRIVATE TM_GOLDEN_NOTES="${CMAKE_CURRENT_SOURCE_DIR}/tests/reference/golden-notes.json")
    add_test (NAME note_parity COMMAND tm_note_parity)
endif()
