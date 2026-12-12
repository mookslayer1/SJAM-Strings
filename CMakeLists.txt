cmake_minimum_required(VERSION 3.22)

# Universal binary on macOS (Apple Silicon + Intel). Must be set before project().
if(APPLE)
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "macOS architectures")
    set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")
endif()

project(SJAMStrings VERSION 1.3.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ---------------------------------------------------------------------------
# Offline DSP tests: plain C++, no JUCE needed (fast, runs anywhere)
# ---------------------------------------------------------------------------
add_executable(SJAMStringsTests Tests/OfflineTests.cpp)
target_include_directories(SJAMStringsTests PRIVATE Source)

option(SJAM_BUILD_PLUGIN "Build the plug-in" ON)
if(NOT SJAM_BUILD_PLUGIN)
    return()
endif()

# ---------------------------------------------------------------------------
# JUCE: use a local checkout if given (-DSJAM_JUCE_PATH=/path/to/JUCE),
# otherwise download it automatically.
# ---------------------------------------------------------------------------
set(SJAM_JUCE_PATH "" CACHE PATH "Optional path to a local JUCE checkout")

if(SJAM_JUCE_PATH)
    add_subdirectory(${SJAM_JUCE_PATH} JUCE)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG        8.0.4
        GIT_SHALLOW    TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

if(APPLE)
    set(SJAM_FORMATS VST3 AU)
else()
    set(SJAM_FORMATS VST3)
endif()

set(SJAM_DEFINES
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

if(UNIX AND NOT APPLE)
    list(APPEND SJAM_DEFINES JUCE_USE_XRANDR=0 JUCE_USE_XINERAMA=0 JUCE_USE_XRENDER=0 JUCE_USE_XCURSOR=0)
endif()

juce_add_plugin(SJAMStrings
    COMPANY_NAME                "SJAM Audio"
    COMPANY_WEBSITE             "https://github.com/mookslayer1"
    BUNDLE_ID                   "com.sjamaudio.sjamstrings"
    PLUGIN_MANUFACTURER_CODE    Sjam
    PLUGIN_CODE                 SjSt
    PRODUCT_NAME                "SJAM Strings"
    DESCRIPTION                 "Fast, smooth string section that bites as you play harder. Modelled + sampled engines with a Test Mode A/B switch."
    FORMATS                     ${SJAM_FORMATS}
    IS_SYNTH                    TRUE
    NEEDS_MIDI_INPUT            TRUE
    NEEDS_MIDI_OUTPUT           FALSE
    IS_MIDI_EFFECT              FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    VST3_CATEGORIES             Instrument Synth
    AU_MAIN_TYPE                kAudioUnitType_MusicDevice
    COPY_PLUGIN_AFTER_BUILD     FALSE)

target_sources(SJAMStrings PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)
target_include_directories(SJAMStrings PRIVATE Source)
target_compile_definitions(SJAMStrings PUBLIC ${SJAM_DEFINES} JUCE_VST3_CAN_REPLACE_VST2=0)

target_link_libraries(SJAMStrings
    PRIVATE
        juce::juce_audio_processors
        juce::juce_audio_formats
        juce::juce_audio_utils
        juce::juce_gui_basics
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# ---------------------------------------------------------------------------
# Real-sample check: loads the installed samples with the plug-in's own loader
# ---------------------------------------------------------------------------
juce_add_console_app(SampleCheck PRODUCT_NAME "SampleCheck")
target_sources(SampleCheck PRIVATE Tests/SampleCheck.cpp)
target_include_directories(SampleCheck PRIVATE Source)
target_compile_definitions(SampleCheck PRIVATE ${SJAM_DEFINES})
target_link_libraries(SampleCheck PRIVATE
    juce::juce_audio_formats
    juce::juce_core
    juce::juce_recommended_config_flags)
