cmake_minimum_required(VERSION 3.22)

project(LyricVisualizer VERSION 0.0.1 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")

# Same JUCE as SoundBox, fetched at configure time: no manual install.
include(FetchContent)
FetchContent_Declare(
  JUCE
  GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
  GIT_TAG 8.0.15
  GIT_SHALLOW ON
)
FetchContent_MakeAvailable(JUCE)

juce_add_plugin(LyricVisualizer
  PRODUCT_NAME "Lyric Visualizer"
  COMPANY_NAME "Dilara"
  BUNDLE_ID com.dilara.lyricvisualizer
  PLUGIN_MANUFACTURER_CODE Dlra       # shared with SoundBox: one developer, one code
  PLUGIN_CODE Lyv1
  FORMATS AU VST3 Standalone
  IS_SYNTH FALSE
  NEEDS_MIDI_INPUT FALSE              # plain aufx: it listens to audio, not MIDI
  NEEDS_MIDI_OUTPUT FALSE
  EDITOR_WANTS_KEYBOARD_FOCUS FALSE   # turns TRUE when the lyric editor arrives (M4)
  COPY_PLUGIN_AFTER_BUILD TRUE        # installs into ~/Library/Audio/Plug-Ins/
)

target_sources(LyricVisualizer PRIVATE
  Source/PluginProcessor.cpp
  Source/PluginEditor.cpp
)

target_compile_definitions(LyricVisualizer PUBLIC
  JUCE_WEB_BROWSER=0
  JUCE_USE_CURL=0
  JUCE_VST3_CAN_REPLACE_VST2=0
)

target_link_libraries(LyricVisualizer
  PRIVATE
    juce::juce_audio_utils
    juce::juce_dsp
  PUBLIC
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags
)

# Onset detector test: `build/onset_test` (synthetic) or `build/onset_test take.wav`
juce_add_console_app(onset_test PRODUCT_NAME "onset_test")
target_sources(onset_test PRIVATE Tests/OnsetTest.cpp)
target_compile_definitions(onset_test PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(onset_test PRIVATE juce::juce_dsp juce::juce_audio_formats
  PUBLIC juce::juce_recommended_config_flags)
