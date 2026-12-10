include("${CMAKE_CURRENT_LIST_DIR}/../ui/sources.cmake")
idf_component_register(SRCS "main.cpp" "device.cpp" "../board/panel.c" "../board/demo_keys.c"
    ${fold_sources} "${fold_sdk}/src/display.cpp" "${fold_sdk}/src/input.cpp" "${fold_sdk}/src/store.cpp"
    INCLUDE_DIRS "../board" ${fold_includes} "${fold_sdk}/third_party/font"
    REQUIRES epdiy elf_loader esp_driver_uart esp_adc fatfs nvs_flash esp_timer mbedtls esp_partition)
target_compile_definitions(${COMPONENT_LIB} PRIVATE ${fold_defines})
set_source_files_properties("${fold_wrench}/wrench.cpp" PROPERTIES COMPILE_OPTIONS "-w")
