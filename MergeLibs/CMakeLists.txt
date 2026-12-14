cmake_minimum_required(VERSION 3.22)

project(MergeLibs)

set(_ARCH aarch64)
set(CMAKE_CXX_STANDARD 26)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

add_executable(merge-libs
    Main.cpp)

target_include_directories(merge-libs
    PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/${_ARCH}/include)

find_library(log-lib log)

target_link_libraries(merge-libs
    PRIVATE
    ${log-lib}
    c++_static
    ${CMAKE_CURRENT_SOURCE_DIR}/${_ARCH}/lib/libLIEF.a)
