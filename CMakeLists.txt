cmake_minimum_required(VERSION 3.20)
set(CMAKE_NINJA_CMCLDEPS_RC OFF)
project(CondemnedFix LANGUAGES CXX RC)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(FATAL_ERROR "CondemnedFix must be built as 32-bit (x86) to match Condemned.exe.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

add_library(dinput8 SHARED
    src/dllmain.cpp
    src/config.cpp
    src/logger.cpp
    src/memory.cpp
    src/diagnostics.cpp
    src/dinput_fix.cpp
    src/d3d9_fix.cpp
    src/display_fix.cpp
    src/qol_fix.cpp
    src/save_fix.cpp
    src/window_fix.cpp
    src/xinput_fix.cpp
    src/dinput8.def
    src/version.rc
)

set_target_properties(dinput8 PROPERTIES
    OUTPUT_NAME "dinput8"
    PREFIX ""
    SUFFIX ".dll"
)

target_include_directories(dinput8 PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_compile_definitions(dinput8 PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    DIRECTINPUT_VERSION=0x0800
    _CRT_SECURE_NO_WARNINGS
)

if(MSVC)
    target_compile_options(dinput8 PRIVATE
        /W4
        /permissive-
        /Zc:__cplusplus
        $<$<CONFIG:Release>:/O2>
    )
    target_link_options(dinput8 PRIVATE
        /OPT:REF
        /OPT:ICF
    )
endif()

target_link_libraries(dinput8 PRIVATE
    user32
    winmm
    dxguid
    ole32
    advapi32
)
