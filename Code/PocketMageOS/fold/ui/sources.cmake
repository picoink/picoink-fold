set(fold_os "${CMAKE_CURRENT_LIST_DIR}/../..")
set(fold_sdk "${fold_os}/lib/PocketMage_SDK/fold")
set(fold_wrench "${CMAKE_CURRENT_LIST_DIR}/../vendor/wrench/src")
include("${fold_sdk}/tools/embed.cmake")
fold_embed(fold_rime "${CMAKE_CURRENT_LIST_DIR}/../assets/rime.bin" rime_asset)
set(fold_sources ${rime_asset} "${CMAKE_CURRENT_LIST_DIR}/pinyin.cpp" "${CMAKE_CURRENT_LIST_DIR}/system.cpp" "${CMAKE_CURRENT_LIST_DIR}/editor.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/apps.cpp" "${CMAKE_CURRENT_LIST_DIR}/script.cpp"
    "${fold_os}/src/elf_app_manifest.cpp" "${fold_os}/src/assets.cpp"
    "${fold_wrench}/wrench.cpp")
set(fold_includes "${CMAKE_CURRENT_LIST_DIR}" "${fold_os}/include" "${fold_wrench}" "${fold_sdk}/include")
set(fold_defines PM_FOLD_SINGLE_SCREEN=1 PM_TARGET_HOST=1 WRENCH_TIME_SLICES WRENCH_PROTECT_STACK_FROM_OVERFLOW)

# Run the coverage check offline on the exact assets linked by each target.
function(fold_check_assets target python)
    set(root "${fold_os}/fold")
    file(GLOB ui_sources "${root}/ui/*.cpp" "${root}/ui/*.h")
    set(check "${CMAKE_CURRENT_BINARY_DIR}/fold-checked.stamp")
    add_custom_command(OUTPUT "${check}"
        COMMAND "${python}" "${root}/tools/check_assets.py"
        COMMAND "${CMAKE_COMMAND}" -E touch "${check}"
        DEPENDS "${root}/tools/check_assets.py" "${root}/assets/rime.bin" "${root}/assets/rime.json"
            "${fold_sdk}/assets/han24.bin" "${fold_sdk}/assets/sources.json" "${fold_sdk}/examples/chinese_note/main.cpp"
            "${root}/main/main.cpp" ${ui_sources}
        VERBATIM)
    add_custom_target(fold_check_glyphs DEPENDS "${check}")
    add_dependencies(${target} fold_check_glyphs)
endfunction()
