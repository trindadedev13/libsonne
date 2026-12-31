cmake_minimum_required(VERSION 3.22)

project(Sonne C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/third_party/VulkUI/CMakeLists.txt)
    message(FATAL_ERROR "VulkUI is missing, run: git submodule update --init")
endif()
add_subdirectory(third_party/VulkUI EXCLUDE_FROM_ALL)

find_library(log-lib log REQUIRED)
find_library(android-lib android REQUIRED)

add_library(sonneapp
    SHARED
    src/Main.cpp
    src/PointerScan.cpp
    src/Process.cpp
    src/Scanner.cpp
    src/App/AndroidApps.cpp
    src/App/Apps.cpp
    src/App/Screen.cpp
    src/App/Target.cpp
    src/VulkUI/Keypad.cpp
    src/VulkUI/ScannerPanel.cpp
    src/VulkUI/VulkUIExt.cpp)
target_include_directories(sonneapp PRIVATE include src)
target_link_libraries(sonneapp PRIVATE vulkui::app vulkui::adaptive ${log-lib} ${android-lib})

# a program, but Android only extracts what is called lib*.so
add_executable(sonnehelper src/Helper/Helper.cpp)
set_target_properties(sonnehelper PROPERTIES OUTPUT_NAME libsonnehelper.so)

foreach(target sonneapp sonnehelper)
    target_link_options(${target} PRIVATE
        -Wl,-z,max-page-size=16384 -Wl,--no-undefined -Wl,--gc-sections -s)
    set_target_properties(${target} PROPERTIES
        LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}
        RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
endforeach()
