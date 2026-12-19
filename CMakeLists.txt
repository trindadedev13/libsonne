cmake_minimum_required(VERSION 3.22)

project(Sonne C CXX ASM)

# check dobby lib
set(dobby-static-lib "${CMAKE_CURRENT_SOURCE_DIR}/lib/libdobby.a")
if(NOT EXISTS "${dobby-static-lib}")
    message(FATAL_ERROR "Expected libdobby.a in: ${CMAKE_CURRENT_SOURCE_DIR}/lib/")
endif()

# check imgui lib
set(imgui-static-lib "${CMAKE_CURRENT_SOURCE_DIR}/lib/libimgui.a")
if(NOT EXISTS "${imgui-static-lib}")
    message(FATAL_ERROR "Expected libimgui.a in: ${CMAKE_CURRENT_SOURCE_DIR}/lib/")
endif()

# find required libraries
find_library(log-lib log               REQUIRED)
find_library(android-lib android       REQUIRED)
find_library(egl-lib EGL               REQUIRED)
find_library(glesv3-lib GLESv3         REQUIRED)
find_library(c++-static-lib c++_static REQUIRED)

set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

configure_file(Config.hpp.in
    ${CMAKE_BINARY_DIR}/Config.hpp)

add_library(sonne
    SHARED
    src/Main.cpp
    src/Process.cpp
    src/ImGuiOverlay.cpp
    src/Elf.cpp
    src/Patcher.cpp

    src/Hooks.cpp
    src/Hooks/EGLHooks.cpp
    src/Hooks/AndroidHooks.cpp
    src/Hooks/SamsungAndroidInputHook.s

    src/Games/ProceduralMap/Seed.cpp)

target_link_libraries(sonne
    PRIVATE
    ${log-lib}
    ${android-lib}
    ${egl-lib}
    ${glesv3-lib}
    ${c++-static-lib}
    ${dobby-static-lib}
    ${imgui-static-lib})

target_include_directories(sonne
    PRIVATE
    ${CMAKE_BINARY_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${IMGUI_DIR})
