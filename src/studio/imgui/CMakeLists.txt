cmake_minimum_required(VERSION 3.24)
project(ReSkateStudioPreview LANGUAGES CXX)

include(FetchContent)
FetchContent_Declare(dear_imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG v1.91.9b
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(dear_imgui)

add_executable(ReSkateStudioPreview WIN32
    preview.cpp shell.cpp
    ${dear_imgui_SOURCE_DIR}/imgui.cpp
    ${dear_imgui_SOURCE_DIR}/imgui_draw.cpp
    ${dear_imgui_SOURCE_DIR}/imgui_tables.cpp
    ${dear_imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${dear_imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp
    ${dear_imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp)
target_include_directories(ReSkateStudioPreview PRIVATE
    ${dear_imgui_SOURCE_DIR} ${dear_imgui_SOURCE_DIR}/backends)
target_compile_features(ReSkateStudioPreview PRIVATE cxx_std_20)
target_compile_definitions(ReSkateStudioPreview PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_options(ReSkateStudioPreview PRIVATE /utf-8)
target_link_libraries(ReSkateStudioPreview PRIVATE d3d11 dxgi d3dcompiler dwmapi)
