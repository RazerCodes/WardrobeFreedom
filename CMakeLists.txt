cmake_minimum_required(VERSION 3.24)
project(WardrobeFreedom LANGUAGES CXX)

set(VISE_SOURCE_DIR "" CACHE PATH "Unpacked VISE SDK source tree")
if(NOT EXISTS "${VISE_SOURCE_DIR}/sdk/include/vise.hpp" OR
   NOT EXISTS "${VISE_SOURCE_DIR}/plugins/vise-menu/src/wardrobe_catalog_data.hpp")
    message(FATAL_ERROR "Set VISE_SOURCE_DIR to an unpacked VISE SDK source tree (1.2.0 for native sliders).")
endif()
if(NOT WIN32 OR NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "Wardrobe Freedom requires a Windows x64 MSVC target.")
endif()

add_library(WardrobeFreedom MODULE
    standalone/Plugin.cpp
    standalone/WardrobeBodyShape.cpp
    standalone/WardrobeSettings.cpp
    standalone/WardrobeWheel.cpp
    standalone/WardrobeShowerCamera.cpp
    standalone/WardrobePad.cpp
    standalone/WardrobeHair.cpp
    standalone/WardrobeExtensions.cpp
    standalone/WardrobeSavedOutfits.cpp
    standalone/WardrobeTrunkOutfits.cpp
    standalone/WardrobeMirror.cpp
    standalone/WardrobeOutfitAction.cpp
    standalone/WardrobeOutfitCompletion.cpp
    standalone/WardrobeFooter.cpp
)
target_compile_features(WardrobeFreedom PRIVATE cxx_std_20)
target_compile_definitions(WardrobeFreedom PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
file(STRINGS "${VISE_SOURCE_DIR}/core/include/vise/game_ui.hpp" VISE_SETTINGS_PAGES REGEX "settings_page_create")
if(VISE_SETTINGS_PAGES)
    target_compile_definitions(WardrobeFreedom PRIVATE WARDROBE_NATIVE_SETTINGS=1)
endif()
target_compile_options(WardrobeFreedom PRIVATE /utf-8 /W4)
target_include_directories(WardrobeFreedom PRIVATE
    standalone
    "${VISE_SOURCE_DIR}/sdk/include"
    "${VISE_SOURCE_DIR}/core/include"
    "${VISE_SOURCE_DIR}/plugins/vise-menu/src"
)
set_target_properties(WardrobeFreedom PROPERTIES
    PREFIX "" SUFFIX ".asi" MSVC_RUNTIME_LIBRARY "MultiThreaded"
)

install(TARGETS WardrobeFreedom LIBRARY DESTINATION plugins)
install(FILES third_party/mirror-styles/plugins/mirror.txt DESTINATION plugins/WardrobeFreedom)
install(FILES
    translations/README.md translations/translation.lang.example
    translations/es.lang translations/fr.lang translations/it.lang translations/pt-br.lang translations/pl.lang
    DESTINATION plugins/WardrobeFreedom/Translations)
install(FILES README.md CHANGELOG.md RELEASE-NOTES.md LICENSE CREDITS.md DESTINATION .)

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
if(BUILD_TESTING)
    add_executable(WardrobeFreedomSavedOutfitsTests test/WardrobeSavedOutfits.cpp)
    target_compile_features(WardrobeFreedomSavedOutfitsTests PRIVATE cxx_std_20)
    target_compile_definitions(WardrobeFreedomSavedOutfitsTests PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_include_directories(WardrobeFreedomSavedOutfitsTests PRIVATE
        "${VISE_SOURCE_DIR}/sdk/include" "${VISE_SOURCE_DIR}/core/include")
    add_test(NAME WardrobeFreedom.SavedOutfits COMMAND WardrobeFreedomSavedOutfitsTests)

    add_executable(WardrobeFreedomMirrorTests test/WardrobeMirror.cpp)
    target_compile_features(WardrobeFreedomMirrorTests PRIVATE cxx_std_20)
    target_compile_definitions(WardrobeFreedomMirrorTests PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_include_directories(WardrobeFreedomMirrorTests PRIVATE standalone
        "${VISE_SOURCE_DIR}/sdk/include"
        "${VISE_SOURCE_DIR}/core/include")
    add_test(NAME WardrobeFreedom.Mirror COMMAND WardrobeFreedomMirrorTests)
endif()

if(BUILD_TESTING AND VISE_SETTINGS_PAGES)
    add_executable(WardrobeFreedomSettingsTests test/WardrobeSettings.cpp)
    target_compile_features(WardrobeFreedomSettingsTests PRIVATE cxx_std_20)
    target_compile_definitions(WardrobeFreedomSettingsTests PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN WARDROBE_NATIVE_SETTINGS=1)
    target_compile_options(WardrobeFreedomSettingsTests PRIVATE /utf-8)
    target_include_directories(WardrobeFreedomSettingsTests PRIVATE "${VISE_SOURCE_DIR}/sdk/include" "${VISE_SOURCE_DIR}/core/include")
    add_test(NAME WardrobeFreedom.Settings COMMAND WardrobeFreedomSettingsTests "${CMAKE_CURRENT_BINARY_DIR}/wardrobe-settings-test.ini")
endif()
