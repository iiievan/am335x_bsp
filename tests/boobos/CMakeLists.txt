cmake_minimum_required(VERSION 3.20)
project(boobos_host_tests LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

enable_testing()

get_filename_component(BSP_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)

add_library(boobos_kernel_host STATIC
    "${BSP_ROOT}/src/kernel/Dispatcher.cpp"
    "${BSP_ROOT}/src/kernel/Clock.cpp"
    "${BSP_ROOT}/src/kernel/Ipc.cpp"
)
target_include_directories(boobos_kernel_host PUBLIC "${BSP_ROOT}/src")

if(MSVC)
    target_compile_options(boobos_kernel_host PUBLIC /W4 /WX /permissive-)
else()
    target_compile_options(boobos_kernel_host PUBLIC -Wall -Wextra -Werror)
endif()

function(add_boobos_test name src)
    add_executable(${name} ${src})
    target_link_libraries(${name} PRIVATE boobos_kernel_host)
    add_test(NAME ${name} COMMAND ${name})
endfunction()

add_boobos_test(test_soul_pool test_soul_pool.cpp)
add_boobos_test(test_lists test_lists.cpp)
add_boobos_test(test_dispatcher test_dispatcher.cpp)
add_boobos_test(test_regressions test_regressions.cpp)
add_boobos_test(test_dispatcher_reference test_dispatcher_reference.cpp)
add_boobos_test(test_clock test_clock.cpp)
add_boobos_test(test_ipc test_ipc.cpp)
add_boobos_test(test_ipc_lifecycle test_ipc_lifecycle.cpp)
add_boobos_test(test_ipc_reference test_ipc_reference.cpp)
