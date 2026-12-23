# juce-oracle: runs SYRP parity scenarios against real JUCE 9.0.4.
# SPDX-License-Identifier: AGPL-3.0-only
cmake_minimum_required(VERSION 3.22)

# Floating-point std::to_chars needs macOS 13.3 or later.
if(APPLE AND NOT CMAKE_OSX_DEPLOYMENT_TARGET)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "13.3" CACHE STRING "Minimum macOS version")
endif()

project(juce_oracle VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

set(JUCE_ORACLE_SCENARIOS_DIR "" CACHE PATH
    "Optional: a SYRP parity/scenarios directory; enables the tests that run the real scenario set")

include(cmake/FetchJUCE.cmake)

juce_add_console_app(juce-oracle
    PRODUCT_NAME "juce-oracle"
    VERSION ${PROJECT_VERSION})

target_sources(juce-oracle PRIVATE
    src/Main.cpp
    src/Hashing.cpp
    src/Json.cpp
    src/MemoryFill.cpp
    src/OutputSink.cpp
    src/Runner.cpp
    src/ScenarioKind.cpp
    src/kinds/AiffFormatKind.cpp
    src/kinds/AudioFiles.cpp
    src/kinds/BigIntegerKind.cpp
    src/kinds/ChildStep.cpp
    src/kinds/ColoursKind.cpp
    src/kinds/CryptoKinds.cpp
    src/kinds/DeviceKinds.cpp
    src/kinds/FlacFormatKind.cpp
    src/kinds/FormatManagerKind.cpp
    src/kinds/ImagesKind.cpp
    src/kinds/KeyFileKind.cpp
    src/kinds/LossyFormatKinds.cpp
    src/kinds/MidiKinds.cpp
    src/kinds/Mp3FormatKind.cpp
    src/kinds/PathsKind.cpp
    src/kinds/PluginListKind.cpp
    src/kinds/RenderKind.cpp
    src/kinds/SamplerKind.cpp
    src/kinds/SelfTestKind.cpp
    src/kinds/StateFormatsKind.cpp
    src/kinds/ValueTreeListenerKind.cpp
    src/kinds/WavFormatKind.cpp)

target_include_directories(juce-oracle PRIVATE src)

target_compile_definitions(juce-oracle PRIVATE
    JUCE_ORACLE_VERSION="${PROJECT_VERSION}"
    JUCE_ORACLE_JUCE_TAG="${JUCE_ORACLE_JUCE_TAG}"
    JUCE_ORACLE_JUCE_COMMIT="${JUCE_ORACLE_JUCE_COMMIT}"
    # Headless console tool: no network stack, no web views, no splash or GUI.
    JUCE_USE_CURL=0
    JUCE_WEB_BROWSER=0
    JUCE_LOAD_CURL_SYMBOLS_LAZILY=0
    JUCE_STANDALONE_APPLICATION=1
    # Assertions reach the logger in Release builds too, so that a kind can record that JUCE made one.
    JUCE_LOG_ASSERTIONS=1
    # The WAV, AIFF, FLAC, Ogg Vorbis, Opus and MP3 codecs. MP3 is off by default in JUCE; the rest are on.
    JUCE_USE_OGGVORBIS=1
    JUCE_USE_MP3AUDIOFORMAT=1
    JUCE_USE_LAME_AUDIO_FORMAT=0
    JUCE_USE_WINDOWS_MEDIA_FORMAT=0
    # Device scenarios bring a device of their own. Without ALSA the build needs no headers for it.
    JUCE_ALSA=0
    JUCE_JACK=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_MODAL_LOOPS_PERMITTED=0)

target_link_libraries(juce-oracle
    PRIVATE
        juce::juce_audio_devices
        juce::juce_audio_formats
        juce::juce_audio_processors_headless
        juce::juce_core
        juce::juce_events
        juce::juce_data_structures
        juce::juce_graphics
        juce::juce_cryptography
        juce::juce_product_unlocking
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags)

install(TARGETS juce-oracle RUNTIME DESTINATION bin)

enable_testing()
include(cmake/Tests.cmake)
