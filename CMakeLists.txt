cmake_minimum_required(VERSION 3.22)
project(ApexMaster VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Use a local ./JUCE checkout if present, otherwise fetch JUCE 8.0.4.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/JUCE/CMakeLists.txt")
    add_subdirectory(JUCE)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.4 GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

set(APEX_FORMATS VST3 Standalone)
if(APPLE)
    list(APPEND APEX_FORMATS AU)
endif()

juce_add_plugin(ApexMaster
    COMPANY_NAME "Apex Audio"
    PLUGIN_MANUFACTURER_CODE Apxa
    PLUGIN_CODE ApxM
    FORMATS ${APEX_FORMATS}
    PRODUCT_NAME "Apex Master"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Fx Mastering Dynamics)

target_sources(ApexMaster PRIVATE Source/PluginProcessor.cpp Source/PluginEditor.cpp)
target_compile_definitions(ApexMaster PUBLIC
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0 JUCE_DISPLAY_SPLASH_SCREEN=0)
target_link_libraries(ApexMaster PRIVATE juce::juce_audio_utils juce::juce_dsp
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_lto_flags juce::juce_recommended_warning_flags)

juce_add_console_app(apex-master-cli PRODUCT_NAME "apex-master-cli")
target_sources(apex-master-cli PRIVATE Source/cli/Main.cpp Source/cli/Mp3Input.cpp Source/engine/MasteringEngine.cpp)
target_compile_definitions(apex-master-cli PRIVATE
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_USE_MP3AUDIOFORMAT=1 JUCE_DISPLAY_SPLASH_SCREEN=0)
target_link_libraries(apex-master-cli PRIVATE juce::juce_audio_formats juce::juce_dsp
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

# Friendly local file-mastering interface; keep the engine next to the executable
# (inside Contents/MacOS on macOS) so no shell or server is required.
juce_add_gui_app(ApexMasterDesktop PRODUCT_NAME "Apex Master Desktop")
target_sources(ApexMasterDesktop PRIVATE Source/desktop/Main.cpp)
target_compile_definitions(ApexMasterDesktop PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
target_link_libraries(ApexMasterDesktop PRIVATE juce::juce_gui_extra juce::juce_audio_utils
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
add_dependencies(ApexMasterDesktop apex-master-cli)
add_custom_command(TARGET ApexMasterDesktop POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:apex-master-cli> $<TARGET_FILE_DIR:ApexMasterDesktop>)

# Development-only shell for exercising the shared mobile UI on desktop.
# Android packaging is separate (ApexMasterAndroid.jucer); JUCE does not support
# Android app generation with its CMake API. This target is not a release app.
option(APEX_BUILD_MOBILE_PROTOTYPE "Build the unfinished mobile prototype on desktop" OFF)
if(APEX_BUILD_MOBILE_PROTOTYPE)
    juce_add_gui_app(ApexMasterMobilePrototype PRODUCT_NAME "Apex Master Prototype")
    target_sources(ApexMasterMobilePrototype PRIVATE Source/mobile/Main.cpp
        Source/engine/MasteringEngine.cpp Source/cli/Mp3Input.cpp)
    target_compile_definitions(ApexMasterMobilePrototype PRIVATE
        JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_USE_MP3AUDIOFORMAT=1)
    target_include_directories(ApexMasterMobilePrototype PRIVATE third_party/signalsmith-stretch/include)
    target_link_libraries(ApexMasterMobilePrototype PRIVATE juce::juce_gui_extra juce::juce_audio_utils juce::juce_dsp
        PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
endif()

include(CTest)
if(BUILD_TESTING)
    add_executable(apex-dsp-tests tests/dsp_tests.cpp)
    add_test(NAME dsp-unit COMMAND apex-dsp-tests)

    add_executable(apex-memory-estimate-tests tests/memory_estimate_tests.cpp)
    add_test(NAME memory-estimate COMMAND apex-memory-estimate-tests)

    add_executable(apex-pitch-analysis-tests tests/pitch_analysis_tests.cpp)
    add_test(NAME pitch-analysis COMMAND apex-pitch-analysis-tests)

    add_executable(apex-pitch-shift-tests tests/pitch_shift_tests.cpp)
    target_include_directories(apex-pitch-shift-tests PRIVATE third_party/signalsmith-stretch/include)
    add_test(NAME pitch-shift COMMAND apex-pitch-shift-tests)

    juce_add_console_app(apex-audio-core-tests PRODUCT_NAME "Apex audio core tests")
    target_sources(apex-audio-core-tests PRIVATE tests/audio_core_tests.cpp)
    target_compile_definitions(apex-audio-core-tests PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
    target_link_libraries(apex-audio-core-tests PRIVATE juce::juce_audio_basics juce::juce_dsp
        PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
    add_test(NAME audio-core COMMAND $<TARGET_FILE:apex-audio-core-tests>)

    juce_add_console_app(apex-private-import-tests PRODUCT_NAME "Apex private import tests")
    target_sources(apex-private-import-tests PRIVATE tests/private_import_tests.cpp)
    target_compile_definitions(apex-private-import-tests PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
    target_link_libraries(apex-private-import-tests PRIVATE juce::juce_core
        PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
    add_test(NAME private-import COMMAND $<TARGET_FILE:apex-private-import-tests>)

    juce_add_console_app(apex-mobile-export-tests PRODUCT_NAME "Apex mobile export tests")
    target_sources(apex-mobile-export-tests PRIVATE tests/mobile_export_tests.cpp)
    target_compile_definitions(apex-mobile-export-tests PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
    target_link_libraries(apex-mobile-export-tests PRIVATE juce::juce_core
        PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
    add_test(NAME mobile-export COMMAND $<TARGET_FILE:apex-mobile-export-tests>)

    juce_add_console_app(apex-mobile-session-tests PRODUCT_NAME "Apex mobile preview session tests")
    target_sources(apex-mobile-session-tests PRIVATE tests/mobile_session_tests.cpp
        Source/engine/MasteringEngine.cpp Source/cli/Mp3Input.cpp)
    target_compile_definitions(apex-mobile-session-tests PRIVATE
        JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_USE_MP3AUDIOFORMAT=1)
    target_include_directories(apex-mobile-session-tests PRIVATE third_party/signalsmith-stretch/include)
    target_link_libraries(apex-mobile-session-tests PRIVATE juce::juce_audio_formats juce::juce_dsp
        PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
    add_test(NAME mobile-session COMMAND $<TARGET_FILE:apex-mobile-session-tests> ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/mp3/stereo-vbr-no-xing.mp3)

    add_executable(apex-vocal-treatment-tests tests/vocal_treatment_tests.cpp)
    target_include_directories(apex-vocal-treatment-tests PRIVATE third_party/signalsmith-stretch/include)
    add_test(NAME vocal-treatment COMMAND apex-vocal-treatment-tests)

    juce_add_console_app(apex-local-ai-tests PRODUCT_NAME "Apex local AI tests")
    target_sources(apex-local-ai-tests PRIVATE tests/local_ai_runner_tests.cpp)
    target_compile_definitions(apex-local-ai-tests PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
    target_link_libraries(apex-local-ai-tests PRIVATE juce::juce_core
        PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
    add_test(NAME local-ai COMMAND $<TARGET_FILE:apex-local-ai-tests>)

    juce_add_console_app(apex-in-process-engine-tests PRODUCT_NAME "Apex in-process engine tests")
    target_sources(apex-in-process-engine-tests PRIVATE tests/in_process_engine_tests.cpp
        Source/engine/MasteringEngine.cpp Source/cli/Mp3Input.cpp)
    target_compile_definitions(apex-in-process-engine-tests PRIVATE
        JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_USE_MP3AUDIOFORMAT=1)
    target_link_libraries(apex-in-process-engine-tests PRIVATE juce::juce_audio_formats juce::juce_dsp
        PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
    add_test(NAME in-process-engine COMMAND $<TARGET_FILE:apex-in-process-engine-tests> $<TARGET_FILE:apex-master-cli> ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/mp3/stereo-vbr-no-xing.mp3)

    juce_add_console_app(apex-desktop-job-tests PRODUCT_NAME "Apex desktop job tests")
    target_sources(apex-desktop-job-tests PRIVATE tests/desktop_job_tests.cpp)
    target_compile_definitions(apex-desktop-job-tests PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
    target_link_libraries(apex-desktop-job-tests PRIVATE juce::juce_core
        PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
    add_test(NAME desktop-job COMMAND $<TARGET_FILE:apex-desktop-job-tests> $<TARGET_FILE:apex-master-cli> ${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/mp3/stereo-vbr-no-xing.mp3)
    add_test(NAME desktop-smoke COMMAND $<TARGET_FILE:ApexMasterDesktop> --smoke-test)

    juce_add_console_app(apex-plugin-tests PRODUCT_NAME "Apex plugin tests")
    target_sources(apex-plugin-tests PRIVATE tests/plugin_tests.cpp Source/PluginProcessor.cpp Source/PluginEditor.cpp)
    target_compile_definitions(apex-plugin-tests PRIVATE
        JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0 JUCE_DISPLAY_SPLASH_SCREEN=0)
    target_link_libraries(apex-plugin-tests PRIVATE juce::juce_audio_utils juce::juce_dsp
        PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
    add_test(NAME plugin-processor COMMAND $<TARGET_FILE:apex-plugin-tests>)

    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    add_test(NAME mp3-regressions COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_mp3.py $<TARGET_FILE:apex-master-cli>)
    add_test(NAME cli-regressions COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_cli.py $<TARGET_FILE:apex-master-cli>)
    add_test(NAME dsp-reference COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/verify.py $<TARGET_FILE:apex-master-cli>)
endif()
