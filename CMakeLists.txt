cmake_minimum_required(VERSION 3.22)

project(Sonne C CXX ASM)

# check dobby lib
set(dobby-static-lib "${CMAKE_CURRENT_SOURCE_DIR}/lib/libdobby.a")
if(NOT EXISTS "${dobby-static-lib}")
    message(FATAL_ERROR "Expected libdobby.a in: ${CMAKE_CURRENT_SOURCE_DIR}/lib/")
endif()

# who draws the overlay
set(SONNE_UI "vulkui" CACHE STRING "Library of the overlay: vulkui or imgui")
set_property(CACHE SONNE_UI PROPERTY STRINGS vulkui imgui)

if(SONNE_UI STREQUAL "vulkui")
    set(vulkui-dir "${CMAKE_CURRENT_SOURCE_DIR}/third_party/VulkUI")
    if(NOT EXISTS "${vulkui-dir}/CMakeLists.txt")
        message(FATAL_ERROR "VulkUI is missing, run: git submodule update --init")
    endif()

    # vulkui::app stays out: it opens windows of its own, and has an ANativeActivity_onCreate
    # that could be taken by the one of the game
    set(VULKUI_APP OFF CACHE BOOL "" FORCE)
    set(VULKUI_GLASS OFF CACHE BOOL "" FORCE)
    add_subdirectory(${vulkui-dir} EXCLUDE_FROM_ALL)
    # there may be no CMAKE_BUILD_TYPE, and this runs in each frame
    target_compile_options(vulkui PRIVATE -O2)
    target_compile_options(vulkui_md3 PRIVATE -O2)

    find_library(mediandk-lib mediandk REQUIRED)
    set(ui-sources
        src/VulkUI/Compact.cpp
        src/VulkUI/GlCompositor.cpp
        src/VulkUI/Keypad.cpp
        src/VulkUI/Overlay.cpp
        src/VulkUI/ScannerPanel.cpp)
    set(ui-libs vulkui::md3 ${mediandk-lib})
elseif(SONNE_UI STREQUAL "imgui")
    set(imgui-static-lib "${CMAKE_CURRENT_SOURCE_DIR}/lib/libimgui.a")
    if(NOT EXISTS "${imgui-static-lib}")
        message(FATAL_ERROR "Expected libimgui.a in: ${CMAKE_CURRENT_SOURCE_DIR}/lib/")
    endif()
    set(ui-sources src/ImGuiOverlay.cpp)
    set(ui-libs ${imgui-static-lib})
else()
    message(FATAL_ERROR "SONNE_UI has to be vulkui or imgui, not: ${SONNE_UI}")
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
    src/Scanner.cpp
    ${ui-sources}
    src/Elf.cpp
    src/Patcher.cpp

    src/Hooks.cpp
    src/Hooks/EGLHooks.cpp
    src/Hooks/AndroidHooks.cpp
    src/Hooks/MotionAction.cpp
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
    ${ui-libs})

target_include_directories(sonne
    PRIVATE
    ${CMAKE_BINARY_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/include)
