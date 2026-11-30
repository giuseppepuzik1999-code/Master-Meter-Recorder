cmake_minimum_required(VERSION 3.22)

project(MasterMeterRecorder VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13" CACHE STRING "Minimum macOS version")

if(APPLE)
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Universal binary")
endif()

option(MMR_BUILD_TESTS "Build the core unit tests" ON)

# JUCE: use a local checkout via -DJUCE_DIR=/path/to/JUCE, otherwise download it.
set(JUCE_DIR "" CACHE PATH "Path to a local JUCE checkout (optional)")

if(JUCE_DIR)
    add_subdirectory(${JUCE_DIR} JUCE EXCLUDE_FROM_ALL)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 8.0.15
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

juce_add_plugin(MasterMeterRecorder
    COMPANY_NAME "Bebe"
    PRODUCT_NAME "Master Meter Recorder"
    PLUGIN_MANUFACTURER_CODE Bebe
    PLUGIN_CODE Mmrc
    FORMATS VST3 AU Standalone
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    VST3_CATEGORIES Fx Analyzer
    AU_MAIN_TYPE kAudioUnitType_Effect
    COPY_PLUGIN_AFTER_BUILD FALSE)

target_sources(MasterMeterRecorder PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/ClipExporter.cpp)

target_include_directories(MasterMeterRecorder PRIVATE Source)

target_compile_definitions(MasterMeterRecorder PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0)

target_link_libraries(MasterMeterRecorder
    PRIVATE
        juce::juce_audio_utils
        juce::juce_audio_formats
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

if(MMR_BUILD_TESTS)
    enable_testing()
    add_executable(MMRCoreTests tests/CoreTests.cpp)
    target_include_directories(MMRCoreTests PRIVATE Source)
    add_test(NAME MMRCoreTests COMMAND MMRCoreTests)

    # End-to-end test against the plugin's shared code (processor + exporter + editor)
    juce_add_console_app(MMRPluginSmokeTest PRODUCT_NAME "MMR Plugin Smoke Test")
    target_sources(MMRPluginSmokeTest PRIVATE
        tests/PluginSmokeTest.cpp
        Source/PluginProcessor.cpp
        Source/PluginEditor.cpp
        Source/ClipExporter.cpp)
    target_include_directories(MMRPluginSmokeTest PRIVATE Source)
    target_compile_definitions(MMRPluginSmokeTest PRIVATE
        JucePlugin_Name="Master Meter Recorder"
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_MODAL_LOOPS_PERMITTED=1)
    target_link_libraries(MMRPluginSmokeTest PRIVATE
        juce::juce_audio_utils
        juce::juce_audio_formats
        juce::juce_recommended_config_flags)
    add_test(NAME MMRPluginSmokeTest COMMAND MMRPluginSmokeTest)
endif()
