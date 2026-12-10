include("${CMAKE_CURRENT_LIST_DIR}/../ui/sources.cmake")
fold_embed(fold_han24 "${fold_sdk}/assets/han24.bin" han_asset)
if(NOT CONFIG_FOLD_ORIGINAL_V7)
    set(board_keys "../board/demo_keys.c")
endif()
idf_component_register(SRCS ${han_asset} "main.cpp" "device.cpp" "../board/panel.c" "../board/a2_frame.c" ${board_keys}
    ${fold_sources} "${fold_sdk}/src/display.cpp" "${fold_sdk}/src/input.cpp" "${fold_sdk}/src/store.cpp"
    INCLUDE_DIRS "../board" ${fold_includes} "${fold_sdk}/third_party/font"
    REQUIRES epdiy elf_loader esp_driver_uart esp_adc fatfs nvs_flash esp_timer mbedtls esp_partition)
target_compile_definitions(${COMPONENT_LIB} PRIVATE ${fold_defines})
set_source_files_properties("${fold_wrench}/wrench.cpp" PROPERTIES COMPILE_OPTIONS "-w")
fold_check_assets(${COMPONENT_LIB} "${PYTHON}")

set(FOLD_A2_PROFILE "" CACHE FILEPATH "Optional ED060KD1C2 A2 header generated for another temperature range")
if(FOLD_A2_PROFILE AND NOT CMAKE_SCRIPT_MODE_FILE)
    get_filename_component(profile "${FOLD_A2_PROFILE}" ABSOLUTE BASE_DIR "${CMAKE_SOURCE_DIR}")
    target_compile_definitions(${COMPONENT_LIB} PRIVATE FOLD_A2_PROFILE="${profile}")
endif()
