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
    core/Sounds.cpp
    core/WebAudio.cpp
    core/Engine.cpp
    core/TakeEncoder.cpp
    core/Instrument.cpp)
target_include_directories (tm_core PUBLIC core)
set_target_properties (tm_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
if (NOT MSVC)
    target_compile_options (tm_core PRIVATE -Wall -Wextra -ffp-contract=off)
endif()
if (TM_SANITIZE)
    target_compile_options (tm_core PUBLIC -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options (tm_core PUBLIC -fsanitize=address,undefined)
endif()

# ---- the plugin (JUCE 9) ----
if (TM_BUILD_PLUGIN)
    include (FetchContent)
    # Use a local JUCE checkout with -DFETCHCONTENT_SOURCE_DIR_JUCE=/path/to/JUCE
    FetchContent_Declare (JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 9.0.6
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable (JUCE)

    juce_add_plugin (TrommelMaschine
        PRODUCT_NAME "Trommel Maschine"
        COMPANY_NAME "A Better Internet"
        BUNDLE_ID "net.abetterinternet.trommelmaschine"
        PLUGIN_MANUFACTURER_CODE Abin
        PLUGIN_CODE Trml
        FORMATS AU VST3 Standalone
        IS_SYNTH TRUE
        NEEDS_MIDI_INPUT FALSE
        NEEDS_MIDI_OUTPUT TRUE
        IS_MIDI_EFFECT FALSE
        EDITOR_WANTS_KEYBOARD_FOCUS TRUE
        NEEDS_WEB_BROWSER TRUE
        COPY_PLUGIN_AFTER_BUILD FALSE
        VST3_CATEGORIES Instrument Drum
        AU_MAIN_TYPE kAudioUnitType_MusicDevice
        DESCRIPTION "Bauhaus drum machine with fills, humanize and 24-bit recording")

    juce_add_binary_data (TrommelMaschineUI SOURCES ui/dist/index.html)

    target_sources (TrommelMaschine PRIVATE
        source/Params.cpp
        source/TakeWriter.cpp
        source/PluginProcessor.cpp
        source/PluginEditor.cpp)

    target_compile_definitions (TrommelMaschine PUBLIC
        JUCE_WEB_BROWSER=1
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_VST3_EMULATE_MIDI_CC_WITH_PARAMETERS=0
        JUCE_STRICT_REFCOUNTEDPOINTER=1)

    target_link_libraries (TrommelMaschine
        PRIVATE
            tm_core
            TrommelMaschineUI
            juce::juce_audio_utils
            juce::juce_gui_extra
        PUBLIC
            juce::juce_recommended_config_flags
            juce::juce_recommended_lto_flags
            juce::juce_recommended_warning_flags)

    # Host test: loads the built plugin through JUCE's plugin hosting (VST3, and AU on macOS)
    if (TM_BUILD_TESTS)
        juce_add_console_app (TrommelHostTest PRODUCT_NAME "TrommelHostTest")
        target_sources (TrommelHostTest PRIVATE tests/host/HostTest.cpp)
        target_compile_definitions (TrommelHostTest PRIVATE
            JUCE_PLUGINHOST_VST3=1
            JUCE_PLUGINHOST_AU=$<BOOL:${APPLE}>
            JUCE_MODAL_LOOPS_PERMITTED=1
            JUCE_WEB_BROWSER=0
            JUCE_USE_CURL=0)
        target_link_libraries (TrommelHostTest PRIVATE
            tm_core
            juce::juce_audio_processors
            juce::juce_gui_extra
            juce::juce_recommended_config_flags)
        if (APPLE)
            target_link_libraries (TrommelHostTest PRIVATE "-framework CoreAudioKit")   # AU hosting (AUGenericView)
        endif()
        add_dependencies (TrommelHostTest TrommelMaschine_VST3)
    endif()
endif()

if (TM_BUILD_TESTS)
    enable_testing()
    add_executable (tm_note_parity tests/NoteParityTest.cpp)
    target_link_libraries (tm_note_parity PRIVATE tm_core)
    target_compile_definitions (tm_note_parity PRIVATE TM_GOLDEN_NOTES="${CMAKE_CURRENT_SOURCE_DIR}/tests/reference/golden-notes.json")
    add_test (NAME note_parity COMMAND tm_note_parity)

    add_executable (tm_level_parity tests/LevelParityTest.cpp)
    target_link_libraries (tm_level_parity PRIVATE tm_core)
    target_compile_definitions (tm_level_parity PRIVATE TM_GOLDEN_LEVELS="${CMAKE_CURRENT_SOURCE_DIR}/tests/reference/golden-levels.json")
    add_test (NAME level_parity COMMAND tm_level_parity)

    add_executable (tm_waveform_parity tests/WaveformParityTest.cpp)
    target_link_libraries (tm_waveform_parity PRIVATE tm_core)
    target_compile_definitions (tm_waveform_parity PRIVATE TM_GOLDEN_WAVEFORMS="${CMAKE_CURRENT_SOURCE_DIR}/tests/reference/golden-waveforms.json")
    add_test (NAME waveform_parity COMMAND tm_waveform_parity)

    add_executable (tm_export_parity tests/ExportParityTest.cpp)
    target_link_libraries (tm_export_parity PRIVATE tm_core)
    target_compile_definitions (tm_export_parity PRIVATE TM_GOLDEN_EXPORT="${CMAKE_CURRENT_SOURCE_DIR}/tests/reference/golden-export.json")
    add_test (NAME export_parity COMMAND tm_export_parity)

    add_executable (tm_instrument_test tests/InstrumentTest.cpp)
    target_link_libraries (tm_instrument_test PRIVATE tm_core)
    target_compile_definitions (tm_instrument_test PRIVATE TM_GOLDEN_LEVELS="${CMAKE_CURRENT_SOURCE_DIR}/tests/reference/golden-levels.json")
    add_test (NAME instrument COMMAND tm_instrument_test)
endif()
