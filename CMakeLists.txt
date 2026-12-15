cmake_minimum_required(VERSION 3.22)

project(Sonne CXX)

set(CMAKE_CXX_STANDARD 26)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

configure_file(Config.hpp.in
    ${CMAKE_BINARY_DIR}/Config.hpp)

add_library(a64hook_static
    STATIC
    And64InlineHook.cpp)

add_library(sonne
    SHARED
    Main.cpp
    Process.cpp
    Hooks.cpp
    Elf.cpp
    Patcher.cpp)

find_library(log-lib log)

target_link_libraries(sonne
    PRIVATE
    ${log-lib}
    c++_static
    a64hook_static)

target_include_directories(sonne
    PRIVATE
    ${CMAKE_BINARY_DIR})
