cmake_minimum_required(VERSION 3.22)
project(Yosegi VERSION 0.1.0 LANGUAGES C CXX)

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

add_library(yosegi_options INTERFACE)
target_compile_definitions(yosegi_options INTERFACE
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_STRICT_REFCOUNTEDPOINTER=1 JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_PLUGINHOST_VST3=1 JUCE_ASIO=1 JUCE_WASAPI=1 JUCE_MODAL_LOOPS_PERMITTED=0 NOMINMAX WIN32_LEAN_AND_MEAN)
if(MSVC)
    target_compile_options(yosegi_options INTERFACE /W4 /utf-8 /wd4100 /wd4458 /wd4244 /wd4267)
endif()

# JUCE is compiled once and shared by the app and the tests.
add_library(yosegi_juce STATIC)
target_link_libraries(yosegi_juce
    PRIVATE juce::juce_audio_utils juce::juce_audio_processors juce::juce_gui_extra
    PUBLIC yosegi_options juce::juce_recommended_config_flags)
target_compile_definitions(yosegi_juce
    PUBLIC JUCE_STANDALONE_APPLICATION=1 INTERFACE $<TARGET_PROPERTY:yosegi_juce,COMPILE_DEFINITIONS>)
target_include_directories(yosegi_juce INTERFACE $<TARGET_PROPERTY:yosegi_juce,INCLUDE_DIRECTORIES>)
set_target_properties(yosegi_juce PROPERTIES POSITION_INDEPENDENT_CODE ON)

# Everything that is not user interface, so it can be tested on its own.
file(GLOB CORE_SOURCES CONFIGURE_DEPENDS src/core/*.cpp)
add_library(yosegi_core STATIC ${CORE_SOURCES})
target_include_directories(yosegi_core PUBLIC src)
target_link_libraries(yosegi_core PUBLIC yosegi_juce)
target_compile_definitions(yosegi_core PRIVATE YOSEGI_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_precompile_headers(yosegi_core PRIVATE src/core/Juce.h)

juce_add_binary_data(yosegi_assets SOURCES
    assets/fonts/IBMPlexSansCondensed-Regular.ttf assets/fonts/IBMPlexSansCondensed-Medium.ttf assets/fonts/IBMPlexSansCondensed-SemiBold.ttf assets/icon.png)

# The interface, as a library so that the window tests can drive it.
file(GLOB APP_SOURCES CONFIGURE_DEPENDS src/app/*.cpp)
list(FILTER APP_SOURCES EXCLUDE REGEX "Main\\.cpp$")
add_library(yosegi_app STATIC ${APP_SOURCES})
target_link_libraries(yosegi_app PUBLIC yosegi_core yosegi_assets)
target_precompile_headers(yosegi_app PRIVATE src/app/Look.h)

file(GLOB TEST_SOURCES CONFIGURE_DEPENDS tests/*.cpp)
juce_add_console_app(yosegi_tests PRODUCT_NAME yosegi_tests)
target_sources(yosegi_tests PRIVATE ${TEST_SOURCES})
target_link_libraries(yosegi_tests PRIVATE yosegi_core)
