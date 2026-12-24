cmake_minimum_required(VERSION 3.22)
project(Sangam VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>") # no separate runtime to install

# Uses a local JUCE checkout when JUCE_DIR is set, otherwise fetches the pinned release.
set(JUCE_VERSION 9.0.7)
if(DEFINED ENV{JUCE_DIR} AND NOT DEFINED FETCHCONTENT_SOURCE_DIR_JUCE)
    set(FETCHCONTENT_SOURCE_DIR_JUCE "$ENV{JUCE_DIR}")
endif()
include(FetchContent)
FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG ${JUCE_VERSION} GIT_SHALLOW ON)
FetchContent_MakeAvailable(JUCE)

add_library(sangam_options INTERFACE)
target_compile_definitions(sangam_options INTERFACE
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_STRICT_REFCOUNTEDPOINTER=1 JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_PLUGINHOST_VST3=1 JUCE_ASIO=1 JUCE_WASAPI=1 JUCE_MODAL_LOOPS_PERMITTED=0 NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(sangam_options INTERFACE /W4 /utf-8 /wd4100 /wd4458 /wd4244 /wd4267)
endif()

# JUCE is compiled once and shared by the app and the tests.
add_library(sangam_juce STATIC)
target_link_libraries(sangam_juce
    PRIVATE juce::juce_audio_utils juce::juce_audio_processors juce::juce_gui_extra
    PUBLIC sangam_options juce::juce_recommended_config_flags)
target_compile_definitions(sangam_juce
    PUBLIC JUCE_STANDALONE_APPLICATION=1 INTERFACE $<TARGET_PROPERTY:sangam_juce,COMPILE_DEFINITIONS>)
target_include_directories(sangam_juce INTERFACE $<TARGET_PROPERTY:sangam_juce,INCLUDE_DIRECTORIES>)
set_target_properties(sangam_juce PROPERTIES POSITION_INDEPENDENT_CODE ON)

# Everything that is not user interface, so it can be tested on its own.
file(GLOB CORE_SOURCES CONFIGURE_DEPENDS src/core/*.cpp)
add_library(sangam_core STATIC ${CORE_SOURCES})
target_include_directories(sangam_core PUBLIC src)
target_link_libraries(sangam_core PUBLIC sangam_juce)
target_compile_definitions(sangam_core PRIVATE SANGAM_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_precompile_headers(sangam_core PRIVATE src/core/Juce.h)

juce_add_binary_data(sangam_assets SOURCES
    assets/fonts/IBMPlexSansCondensed-Regular.ttf assets/fonts/IBMPlexSansCondensed-Medium.ttf assets/fonts/IBMPlexSansCondensed-SemiBold.ttf assets/icon.png)

# The interface, as a library so that the window tests can drive it.
file(GLOB APP_SOURCES CONFIGURE_DEPENDS src/app/*.cpp)
list(FILTER APP_SOURCES EXCLUDE REGEX "Main\\.cpp$")
add_library(sangam_app STATIC ${APP_SOURCES})
target_link_libraries(sangam_app PUBLIC sangam_core sangam_assets)
target_precompile_headers(sangam_app PRIVATE src/app/Look.h)

file(GLOB TEST_SOURCES CONFIGURE_DEPENDS tests/*.cpp)
juce_add_console_app(sangam_tests PRODUCT_NAME sangam_tests)
target_sources(sangam_tests PRIVATE ${TEST_SOURCES})
target_link_libraries(sangam_tests PRIVATE sangam_core)
