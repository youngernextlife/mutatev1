cmake_minimum_required(VERSION 3.22)
project(Mutate VERSION 1.0.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(APPLE)
  set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "")
  set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "")   # universal: Apple Silicon + Intel
  # Apple Silicon refuses unsigned code: ad-hoc sign every build so Logic will load it without a developer account.
  set(CMAKE_XCODE_ATTRIBUTE_CODE_SIGN_IDENTITY "-" CACHE STRING "")
  set(CMAKE_XCODE_ATTRIBUTE_CODE_SIGNING_REQUIRED "NO" CACHE STRING "")
  set(CMAKE_XCODE_ATTRIBUTE_ENABLE_HARDENED_RUNTIME "NO" CACHE STRING "")
endif()
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/JUCE/CMakeLists.txt)
  add_subdirectory(JUCE)
else()
  include(FetchContent)
  FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.6 GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(JUCE)
endif()

# ---- JUCE-free sound engine (analysis, genome, hybrid voice, layer combiner)
add_library(MutateCore STATIC Source/Analysis.cpp Source/Hybrid.cpp Source/Mode2.cpp)
target_include_directories(MutateCore PUBLIC Source)
set_target_properties(MutateCore PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_executable(mutate_test Tests/core_test.cpp)
target_link_libraries(mutate_test PRIVATE MutateCore)

# ---- the plugin
if(APPLE)
  set(MUTATE_FORMATS AU VST3 Standalone)
else()
  set(MUTATE_FORMATS VST3 Standalone)
endif()
juce_add_plugin(Mutate
  COMPANY_NAME "youngernextlife"
  PLUGIN_MANUFACTURER_CODE Ynlf
  PLUGIN_CODE Mut1
  PRODUCT_NAME "Mutate"
  PLUGIN_NAME "Mutate"
  BUNDLE_ID com.youngernextlife.mutate
  AU_EXPORT_PREFIX MutateAU
  VST3_CATEGORIES Instrument Synth
  DESCRIPTION "Mutate One-Shot Suite"
  IS_SYNTH TRUE
  NEEDS_MIDI_INPUT TRUE
  NEEDS_MIDI_OUTPUT FALSE
  AU_MAIN_TYPE kAudioUnitType_MusicDevice
  FORMATS ${MUTATE_FORMATS}
  COPY_PLUGIN_AFTER_BUILD TRUE)
target_sources(Mutate PRIVATE Source/PluginProcessor.cpp Source/PluginEditor.cpp)
target_compile_definitions(Mutate PUBLIC
  JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0 JUCE_DISPLAY_SPLASH_SCREEN=0)
target_link_libraries(Mutate PRIVATE MutateCore
  juce::juce_audio_utils juce::juce_audio_processors juce::juce_audio_formats juce::juce_gui_extra
  PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

# ---- headless processor test (no GUI shown): loads a sample, bakes both modes, plays MIDI, random trigger
juce_add_console_app(mutate_processor_test PRODUCT_NAME "mutate_processor_test")
target_sources(mutate_processor_test PRIVATE Tests/processor_test.cpp Source/PluginProcessor.cpp Source/PluginEditor.cpp)
target_compile_definitions(mutate_processor_test PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_STANDALONE_APPLICATION=1 JUCE_MODAL_LOOPS_PERMITTED=1)
target_link_libraries(mutate_processor_test PRIVATE MutateCore juce::juce_audio_utils juce::juce_audio_processors juce::juce_audio_formats juce::juce_gui_extra juce::juce_recommended_config_flags)
