cmake_minimum_required(VERSION 3.28.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(openroom_zephyr_controller_tests LANGUAGES C)

set(controller_dir "${CMAKE_CURRENT_LIST_DIR}/../../../../shared/controller")
set(runtime_dir "${CMAKE_CURRENT_LIST_DIR}/../../src")
target_include_directories(app PRIVATE "${controller_dir}" "${controller_dir}/tests" "${runtime_dir}")
target_sources(app PRIVATE
    src/controller_test.c
    src/runtime_test.c
    "${controller_dir}/controller.c"
    "${runtime_dir}/controller_runtime.c"
)
