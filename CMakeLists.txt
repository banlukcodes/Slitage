cmake_minimum_required(VERSION 3.22)

# Xcode 27 supports macOS 12 and later. Universal binary: Apple Silicon + Intel.
set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING "Minimum macOS version")
set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Architectures to build")

project(Slitage VERSION 2.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_subdirectory(JUCE)

# The sound engine: cassette and perceptual codec (no GUI code, also used by the tests)
set(SLITAGE_DSP_SOURCES
    Source/dsp/TapeModel.cpp
    Source/dsp/Codec.cpp
    Source/dsp/Emphasis.cpp
    Source/dsp/AnalogSections.cpp
    Source/dsp/Engine.cpp)

# Checking for, downloading and installing new versions (the Update button)
set(SLITAGE_UPDATE_SOURCES
    Source/update/UpdateCore.cpp
    Source/update/UpdateService.cpp)

set(SLITAGE_PLUGIN_SOURCES
    ${SLITAGE_DSP_SOURCES}
    ${SLITAGE_UPDATE_SOURCES}
    Source/Parameters.cpp
    Source/Presets.cpp
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/gui/LookAndFeel.cpp
    Source/gui/Controls.cpp
    Source/gui/Views.cpp)

# The version number is only written in project() above; everything else takes it from here.
set(SLITAGE_DEFINITIONS
    "SLITAGE_VERSION_STRING=\"${PROJECT_VERSION}\""
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0)

# The Swedish manual is embedded so the plug-in can open it on any computer.
juce_add_binary_data(SlitageBinaryData SOURCES Docs/Slitage-manual.html)

#==============================================================================
# The plug-in: AU (Logic, GarageBand), VST3 (Reaper, Cubase, Ableton, Studio One...),
# AAX (Pro Tools, needs PACE signing) and a standalone app.
juce_add_plugin(Slitage
    VERSION ${PROJECT_VERSION}
    # Hosts list the plug-in under this maker. The bundle id and the manufacturer code are from when the maker
    # was called Lindra Audio. Hosts find the plug-in in saved sessions by the codes, so they stay as they are.
    COMPANY_NAME "Kompass"
    BUNDLE_ID "se.lindraaudio.slitage"
    PLUGIN_MANUFACTURER_CODE Lnda
    PLUGIN_CODE Sltg
    FORMATS AU VST3 AAX Standalone
    PRODUCT_NAME "Slitage"
    DESCRIPTION "Cassette and codec texture"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD TRUE
    VST3_CATEGORIES Fx Distortion
    AU_MAIN_TYPE kAudioUnitType_Effect
    AAX_CATEGORY AAX_ePlugInCategory_Harmonic
    AAX_COPY_DIR "${CMAKE_SOURCE_DIR}/Release/AAX (unsigned)"
    MICROPHONE_PERMISSION_ENABLED TRUE
    MICROPHONE_PERMISSION_TEXT "Slitage processes the audio input in standalone mode.")

target_sources(Slitage PRIVATE ${SLITAGE_PLUGIN_SOURCES})
target_include_directories(Slitage PRIVATE Source)
target_compile_definitions(Slitage PUBLIC ${SLITAGE_DEFINITIONS})
target_link_libraries(Slitage
    PRIVATE juce::juce_audio_utils juce::juce_dsp SlitageBinaryData
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

#==============================================================================
# Test runners (Apple Silicon only, not installed)
juce_add_console_app(SlitageDspTests PRODUCT_NAME "SlitageDspTests")
target_sources(SlitageDspTests PRIVATE Tests/DspTests.cpp ${SLITAGE_DSP_SOURCES})
target_include_directories(SlitageDspTests PRIVATE Source)
target_compile_definitions(SlitageDspTests PRIVATE ${SLITAGE_DEFINITIONS})
target_link_libraries(SlitageDspTests
    PRIVATE juce::juce_dsp juce::juce_audio_formats
    PUBLIC juce::juce_recommended_config_flags)
set_target_properties(SlitageDspTests PROPERTIES OSX_ARCHITECTURES arm64)

juce_add_console_app(SlitagePluginTests PRODUCT_NAME "SlitagePluginTests")
target_sources(SlitagePluginTests PRIVATE Tests/PluginTests.cpp ${SLITAGE_PLUGIN_SOURCES})
target_include_directories(SlitagePluginTests PRIVATE Source)
target_compile_definitions(SlitagePluginTests PRIVATE ${SLITAGE_DEFINITIONS} JUCE_STANDALONE_APPLICATION=1)
target_link_libraries(SlitagePluginTests
    PRIVATE juce::juce_audio_utils juce::juce_dsp juce::juce_audio_formats SlitageBinaryData
    PUBLIC juce::juce_recommended_config_flags)
set_target_properties(SlitagePluginTests PROPERTIES OSX_ARCHITECTURES arm64)

# Signatures, version checks and a whole update from a local "release page" into temporary folders.
juce_add_console_app(SlitageUpdateTests PRODUCT_NAME "SlitageUpdateTests")
target_sources(SlitageUpdateTests PRIVATE Tests/UpdateTests.cpp ${SLITAGE_UPDATE_SOURCES})
target_include_directories(SlitageUpdateTests PRIVATE Source)
target_compile_definitions(SlitageUpdateTests PRIVATE ${SLITAGE_DEFINITIONS})
target_link_libraries(SlitageUpdateTests
    PRIVATE juce::juce_data_structures
    PUBLIC juce::juce_recommended_config_flags)
set_target_properties(SlitageUpdateTests PROPERTIES OSX_ARCHITECTURES arm64)

# Loads the built AU and VST3 exactly like a DAW does (run after building the plug-in).
juce_add_console_app(SlitageHostTests PRODUCT_NAME "SlitageHostTests" PLUGINHOST_AU TRUE)
target_sources(SlitageHostTests PRIVATE Tests/HostTests.cpp)
target_compile_definitions(SlitageHostTests PRIVATE ${SLITAGE_DEFINITIONS} JUCE_PLUGINHOST_VST3=1)
target_link_libraries(SlitageHostTests
    PRIVATE juce::juce_audio_processors juce::juce_audio_utils
    PUBLIC juce::juce_recommended_config_flags)
set_target_properties(SlitageHostTests PROPERTIES OSX_ARCHITECTURES arm64)
