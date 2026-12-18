cmake_minimum_required(VERSION 3.24)
project(LeftAliveModPlugin LANGUAGES CXX ASM_MASM)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "LeftAliveMod plugin must be built for x64 (64-bit) only.")
endif()

include(FetchContent)

# 1. MinHook (MIT/BSD x64 hooking library)
FetchContent_Declare(
    minhook
    GIT_REPOSITORY https://github.com/TsudaKageyu/minhook.git
    GIT_TAG        master
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(minhook)

# 2. Dear ImGui (v1.91.6 - D3D11 + Win32 backends)
FetchContent_Declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG        v1.91.6
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(imgui)

add_library(imgui_dx11 STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp
)
target_include_directories(imgui_dx11 PUBLIC
    ${imgui_SOURCE_DIR}
    ${imgui_SOURCE_DIR}/backends
)
target_link_libraries(imgui_dx11 PUBLIC d3d11 dxgi)

# 3. LeftAliveMod proxy DLL (output filename: version.dll)
add_library(version SHARED
    dllmain.cpp
    version.def
    proxy/version_proxy.h
    proxy/version_proxy.cpp
    proxy/version_trampolines.asm
    core/logger.h
    core/logger.cpp
    core/config.h
    core/config.cpp
    core/gdat_patcher.h
    core/gdat_patcher.cpp
    core/wave_bridge.h
    core/wave_bridge.cpp
    core/mem_scanner.h
    core/mem_scanner.cpp
    hooks/dx11_overlay.h
    hooks/dx11_overlay.cpp
    hooks/file_hook.h
    hooks/file_hook.cpp
    hooks/luajit_probe.h
    hooks/luajit_probe.cpp
    ui/mod_ui.h
    ui/mod_ui.cpp
)

set_target_properties(version PROPERTIES
    OUTPUT_NAME "version"
    PREFIX ""
    SUFFIX ".dll"
)

target_include_directories(version PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

target_compile_definitions(version PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    UNICODE
    _UNICODE
    _CRT_SECURE_NO_WARNINGS
)

if(MSVC)
    target_compile_options(version PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:/W4 /utf-8 /EHsc>
    )
    # Use static CRT so version.dll has zero VC++ redistributable mismatch issues in game directory
    set_property(TARGET version PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    set_property(TARGET imgui_dx11 PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    set_property(TARGET minhook PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

target_link_libraries(version PRIVATE
    minhook
    imgui_dx11
    d3d11
    dxgi
)
