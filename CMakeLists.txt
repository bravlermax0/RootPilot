cmake_minimum_required(VERSION 3.20)
project(RootPilot CXX)

# Build modes:
#   default                     -> one executable target with all app sources
#   AGENT_SPLIT_MODULES=ON      -> modules: imgui_lib / module_core (LLM, tools, agent) /
#                                  module_ui (GUI) built as static libraries + thin exe
#   AGENT_UNITY_BUILD=ON        -> all app .cpp compiled as ONE translation unit
#                                  (Dear ImGui is always built separately: it does not
#                                  support unity builds)
#
# Toolchain: MSVC (cl.exe) is the primary target; clang-cl / MinGW-w64 / llvm-mingw also work.

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(MSVC)
    add_compile_options(/utf-8 /EHsc /W4)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
else()
    add_compile_options(-Wall -Wextra)
endif()

add_compile_definitions(UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)

set(IMGUI_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui)
set(IMGUI_SOURCES
    ${IMGUI_DIR}/imgui.cpp
    ${IMGUI_DIR}/imgui_draw.cpp
    ${IMGUI_DIR}/imgui_tables.cpp
    ${IMGUI_DIR}/imgui_widgets.cpp
    ${IMGUI_DIR}/backends/imgui_impl_win32.cpp
    ${IMGUI_DIR}/backends/imgui_impl_dx11.cpp
)

set(CORE_SOURCES
    src/agent.cpp
    src/llm_client.cpp
    src/tools.cpp
    src/screenshot.cpp
    src/http_winhttp.cpp
    src/json.cpp
    src/util.cpp
    src/audit.cpp
    src/config.cpp
    src/errors.cpp
    src/i18n.cpp
)

set(SYSTEM_LIBS user32 gdi32 shell32 winhttp d3d11 dxgi d3dcompiler dwmapi)

option(AGENT_BUILD_TESTS "Build host-side logic tests (JSON parser, tool-call fallback)" OFF)

# Platform-independent logic tests (JSON parser + fallback tool-call extraction).
# These stub out WinHTTP and run on any host compiler; when enabled, only tests are built.
if(AGENT_BUILD_TESTS)
    add_executable(test_logic tests/test_logic.cpp src/json.cpp src/llm_client.cpp tests/stub_host.cpp)
    target_include_directories(test_logic PRIVATE src)
    return()
endif()

# Dear ImGui is always its own module (no unity build there).
add_library(imgui_lib STATIC ${IMGUI_SOURCES})
target_include_directories(imgui_lib PUBLIC ${IMGUI_DIR} ${IMGUI_DIR}/backends)

if(AGENT_SPLIT_MODULES)
    add_library(module_core STATIC ${CORE_SOURCES})
    target_include_directories(module_core PUBLIC src)

    add_library(module_ui STATIC src/gui.cpp)
    target_include_directories(module_ui PUBLIC src)
    target_link_libraries(module_ui PUBLIC module_core imgui_lib)

    add_executable(RootPilot WIN32 src/main.cpp)
    target_include_directories(RootPilot PRIVATE src)
    target_link_libraries(RootPilot PRIVATE module_ui module_core imgui_lib ${SYSTEM_LIBS})
else()
    add_executable(RootPilot WIN32 src/main.cpp src/gui.cpp ${CORE_SOURCES})
    target_include_directories(RootPilot PRIVATE src)
    target_link_libraries(RootPilot PRIVATE imgui_lib ${SYSTEM_LIBS})

    if(AGENT_UNITY_BUILD)
        set_target_properties(RootPilot PROPERTIES UNITY_BUILD ON UNITY_BUILD_BATCH_SIZE 0)
    endif()
endif()

