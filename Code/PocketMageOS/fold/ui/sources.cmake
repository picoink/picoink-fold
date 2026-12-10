set(fold_os "${CMAKE_CURRENT_LIST_DIR}/../..")
set(fold_sdk "${fold_os}/lib/PocketMage_SDK/fold")
set(fold_wrench "${CMAKE_CURRENT_LIST_DIR}/../vendor/wrench/src")
set(fold_sources "${CMAKE_CURRENT_LIST_DIR}/system.cpp" "${CMAKE_CURRENT_LIST_DIR}/editor.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/apps.cpp" "${CMAKE_CURRENT_LIST_DIR}/script.cpp"
    "${fold_os}/src/elf_app_manifest.cpp" "${fold_os}/src/assets.cpp"
    "${fold_wrench}/wrench.cpp")
set(fold_includes "${CMAKE_CURRENT_LIST_DIR}" "${fold_os}/include" "${fold_wrench}" "${fold_sdk}/include")
set(fold_defines PM_FOLD_SINGLE_SCREEN=1 PM_TARGET_HOST=1 WRENCH_TIME_SLICES WRENCH_PROTECT_STACK_FROM_OVERFLOW)
