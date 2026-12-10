cmake_minimum_required(VERSION 3.16)
project(os_lab6 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
find_package(PkgConfig REQUIRED)
pkg_check_modules(ZMQ REQUIRED IMPORTED_TARGET libzmq)
add_library(protocol STATIC src/protocol/protocol.cpp src/protocol/mailbox.cpp)
target_include_directories(protocol PUBLIC src)
target_link_libraries(protocol PUBLIC PkgConfig::ZMQ)
add_executable(controller
    src/controller/main.cpp
    src/controller/runtime.cpp
    src/controller/messages.cpp
    src/controller/nodes.cpp
    src/controller/input.cpp
    src/controller/execution.cpp
    src/tree/tree.cpp)
add_executable(worker src/worker/main.cpp src/worker/runtime.cpp src/worker/task.cpp)
target_link_libraries(controller PRIVATE protocol)
target_link_libraries(worker PRIVATE protocol)
foreach(target protocol controller worker)
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wconversion)
endforeach()
include(CTest)
if(BUILD_TESTING)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_test(NAME integration COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/integration.py
        $<TARGET_FILE:controller>)
    set_tests_properties(integration PROPERTIES TIMEOUT 120)
    option(LONG_TESTS "Run the 100 million number stress test" OFF)
    if(LONG_TESTS)
        add_test(NAME max_numbers COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/max_numbers.py
            $<TARGET_FILE:controller>)
        set_tests_properties(max_numbers PROPERTIES TIMEOUT 900 LABELS stress)
    endif()
endif()
