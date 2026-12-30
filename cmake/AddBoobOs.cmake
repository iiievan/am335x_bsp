include_guard(GLOBAL)

# Reuse only Entry (SYS bootstrap and constructor walk), never the baremetal vectors.
function(am335x_use_boobos target)
    set(kernel "${PROJECT_SOURCE_DIR}/src/kernel")
    target_sources(${target} PRIVATE
        "${PROJECT_SOURCE_DIR}/examples/common/baremetal_runtime/startup.s"
        "${kernel}/Dispatcher.cpp" "${kernel}/Clock.cpp" "${kernel}/Ipc.cpp"
        "${kernel}/arch/arm_v7a/Context.S")
    target_compile_definitions(${target} PRIVATE AM335X_BOOBOS=1)
    target_compile_options(${target} PRIVATE -marm)
endfunction()
