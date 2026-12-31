# The app: the scanner of libsonne attached to another process, instead of inside of it.
cmake_minimum_required(VERSION 3.22)

project(SonneApp C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_subdirectory(../third_party/VulkUI vulkui EXCLUDE_FROM_ALL)

# what the app shares with libsonne; it uses none of these
set(_EXTERNAL false)
set(_ENABLE_SCAN false)
set(_ENABLE_HOOKS false)
set(_ENABLE_PATCHES false)
set(_TARGET_NAME sonne)
configure_file(../Config.hpp.in ${CMAKE_BINARY_DIR}/Config.hpp)

find_library(log-lib log REQUIRED)
find_library(android-lib android REQUIRED)

add_library(sonneapp
    SHARED
    src/AndroidApps.cpp
    src/Apps.cpp
    src/Main.cpp
    src/Screen.cpp
    src/Target.cpp
    ../src/PointerScan.cpp
    ../src/Process.cpp
    ../src/Scanner.cpp
    ../src/VulkUI/Keypad.cpp
    ../src/VulkUI/ScannerPanel.cpp
    ../src/VulkUI/VulkUIExt.cpp)
target_include_directories(sonneapp PRIVATE ../include ../src ${CMAKE_BINARY_DIR})
target_link_libraries(sonneapp PRIVATE vulkui::app vulkui::adaptive ${log-lib} ${android-lib})

# a program, but Android only extracts what is called lib*.so
add_executable(sonnehelper src/Helper.cpp)
set_target_properties(sonnehelper PROPERTIES OUTPUT_NAME libsonnehelper.so)

foreach(target sonneapp sonnehelper)
    target_link_options(${target} PRIVATE
        -Wl,-z,max-page-size=16384 -Wl,--no-undefined -Wl,--gc-sections -s)
    set_target_properties(${target} PROPERTIES
        LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}
        RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
endforeach()
