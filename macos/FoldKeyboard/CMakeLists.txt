cmake_minimum_required(VERSION 3.20)
project(FoldKeyboard LANGUAGES OBJCXX)
set(CMAKE_OBJCXX_STANDARD 17)
set(sdk "${CMAKE_CURRENT_SOURCE_DIR}/../../Code/PocketMageOS/lib/PocketMage_SDK/fold")
add_library(fold_keyboard_native STATIC App.mm KeyboardView.mm SerialPort.mm)
target_include_directories(fold_keyboard_native PUBLIC "${sdk}/include" "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_options(fold_keyboard_native PUBLIC -fobjc-arc)
target_link_libraries(fold_keyboard_native PUBLIC "-framework AppKit" "-framework IOKit")
add_executable(FoldKeyboard MACOSX_BUNDLE main.mm)
target_link_libraries(FoldKeyboard PRIVATE fold_keyboard_native)
set_target_properties(FoldKeyboard PROPERTIES OUTPUT_NAME "Fold Keyboard"
    MACOSX_BUNDLE_BUNDLE_NAME "Fold Keyboard"
    MACOSX_BUNDLE_GUI_IDENTIFIER "org.picoink.foldkeyboard" MACOSX_BUNDLE_BUNDLE_VERSION 1
    MACOSX_BUNDLE_SHORT_VERSION_STRING 1.0)

include(CTest)
if(BUILD_TESTING)
    add_executable(FoldKeyboardTest test.mm)
    target_link_libraries(FoldKeyboardTest PRIVATE fold_keyboard_native "-framework CoreGraphics")
    add_test(NAME fold_keyboard_window COMMAND FoldKeyboardTest)
endif()
