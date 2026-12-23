cmake_minimum_required(VERSION 3.24)
project(WardrobeFreedom LANGUAGES CXX)

set(VISE_SOURCE_DIR "" CACHE PATH "Unpacked VISE 0.9.8 source tree")
if(NOT EXISTS "${VISE_SOURCE_DIR}/sdk/include/vise.hpp" OR
   NOT EXISTS "${VISE_SOURCE_DIR}/plugins/vise-menu/src/wardrobe_catalog_data.hpp")
    message(FATAL_ERROR "Set VISE_SOURCE_DIR to an unpacked VISE 0.9.8 source tree.")
endif()
if(NOT WIN32 OR NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "Wardrobe Freedom requires a Windows x64 MSVC target.")
endif()

add_library(WardrobeFreedom MODULE
    standalone/Plugin.cpp
    standalone/WardrobeOutfitAction.cpp
    standalone/WardrobeOutfitCompletion.cpp
    standalone/WardrobeFooter.cpp
)
target_compile_features(WardrobeFreedom PRIVATE cxx_std_20)
target_compile_definitions(WardrobeFreedom PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_options(WardrobeFreedom PRIVATE /utf-8 /W4)
target_include_directories(WardrobeFreedom PRIVATE
    "${VISE_SOURCE_DIR}/sdk/include"
    "${VISE_SOURCE_DIR}/core/include"
    "${VISE_SOURCE_DIR}/plugins/vise-menu/src"
)
set_target_properties(WardrobeFreedom PROPERTIES
    PREFIX "" SUFFIX ".asi" MSVC_RUNTIME_LIBRARY "MultiThreaded"
)

include(CTest)
if(BUILD_TESTING)
    add_executable(WardrobeFreedomLayerTests test/LayerTests.cpp)
    target_compile_features(WardrobeFreedomLayerTests PRIVATE cxx_std_20)
    target_include_directories(WardrobeFreedomLayerTests PRIVATE standalone)
    add_test(NAME WardrobeFreedom.LayerPolicy COMMAND WardrobeFreedomLayerTests)
endif()
if(BUILD_TESTING)
    add_executable(WardrobeFreedomLifecycleTests test/ViseLifecycle.cpp)
    target_compile_features(WardrobeFreedomLifecycleTests PRIVATE cxx_std_20)
    target_include_directories(WardrobeFreedomLifecycleTests PRIVATE "${VISE_SOURCE_DIR}/sdk/include")
    add_test(NAME WardrobeFreedom.Lifecycle
             COMMAND WardrobeFreedomLifecycleTests "$<TARGET_FILE:WardrobeFreedom>")
endif()
if(BUILD_TESTING)
    add_executable(WardrobeFreedomActionTests test/WardrobeActions.cpp)
    target_compile_features(WardrobeFreedomActionTests PRIVATE cxx_std_20)
    target_compile_definitions(WardrobeFreedomActionTests PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_include_directories(WardrobeFreedomActionTests PRIVATE standalone
        "${VISE_SOURCE_DIR}/sdk/include"
        "${VISE_SOURCE_DIR}/core/include"
        "${VISE_SOURCE_DIR}/plugins/vise-menu/src"
    )
    add_test(NAME WardrobeFreedom.WardrobeActions COMMAND WardrobeFreedomActionTests)

    add_executable(WardrobeFreedomFooterTests test/WardrobeFooter.cpp)
    target_compile_features(WardrobeFreedomFooterTests PRIVATE cxx_std_20)
    target_compile_definitions(WardrobeFreedomFooterTests PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_include_directories(WardrobeFreedomFooterTests PRIVATE "${VISE_SOURCE_DIR}/sdk/include" "${VISE_SOURCE_DIR}/core/include")
    add_test(NAME WardrobeFreedom.WardrobeFooter COMMAND WardrobeFreedomFooterTests)
endif()
