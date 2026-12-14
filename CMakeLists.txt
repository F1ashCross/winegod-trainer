cmake_minimum_required(VERSION 3.24)
project(WineGodTrainer LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "WineGodTrainer requires 64-bit MSVC (x64).")
endif()

include(FetchContent)

# Pin Dear ImGui v1.91.8 (verified tag commit dbb5eeaadffb6a3ba6a60de1290312e5802dba5a)
FetchContent_Declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG        v1.91.8
    GIT_SHALLOW    TRUE
)

# Pin MinHook v1.3.3 (verified tag commit 9fbd087432700d73fc571118d6a9697a36443d88)
FetchContent_Declare(
    minhook
    GIT_REPOSITORY https://github.com/TsudaKageyu/minhook.git
    GIT_TAG        v1.3.3
    GIT_SHALLOW    TRUE
)

FetchContent_MakeAvailable(imgui minhook)

add_library(minhook_lib STATIC
    ${minhook_SOURCE_DIR}/src/buffer.c
    ${minhook_SOURCE_DIR}/src/hook.c
    ${minhook_SOURCE_DIR}/src/trampoline.c
    ${minhook_SOURCE_DIR}/src/hde/hde64.c
)
target_include_directories(minhook_lib PUBLIC
    ${minhook_SOURCE_DIR}/include
)
target_compile_definitions(minhook_lib PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)

add_library(imgui_dx STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_dx12.cpp
)
target_include_directories(imgui_dx PUBLIC
    ${imgui_SOURCE_DIR}
    ${imgui_SOURCE_DIR}/backends
)
target_compile_definitions(imgui_dx PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(imgui_dx PRIVATE /utf-8)

add_library(WineGodOverlay SHARED
    src/dll/dllmain.cpp
    src/dll/game_hooks.cpp
    src/dll/overlay_dxgi.cpp
    src/dll/overlay_ui.cpp
    src/dll/object_scan.cpp
    src/dll/speed_hack.cpp
)
target_include_directories(WineGodOverlay PRIVATE
    src
    ${minhook_SOURCE_DIR}/include
)
target_link_libraries(WineGodOverlay PRIVATE
    imgui_dx
    minhook_lib
    d3d11.lib
    winmm.lib
    d3d12.lib
    dxgi.lib
    user32.lib
    gdi32.lib
)
target_compile_definitions(WineGodOverlay PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    UNICODE
    _UNICODE
)
target_compile_options(WineGodOverlay PRIVATE /W4 /utf-8 /EHsc)
set_target_properties(WineGodOverlay PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/bin"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}/bin"
)

add_executable(WineGodInjector
    src/injector/main.cpp
)
target_include_directories(WineGodInjector PRIVATE src)
target_compile_definitions(WineGodInjector PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    UNICODE
    _UNICODE
)
target_compile_options(WineGodInjector PRIVATE /W4 /utf-8 /EHsc)
set_target_properties(WineGodInjector PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/bin"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}/bin"
)
