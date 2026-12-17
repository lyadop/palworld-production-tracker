cmake_minimum_required(VERSION 3.22)
project(LoggingTrackerDashboard LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Single source of truth for mod display metadata
set(MOD_META_FILE "${CMAKE_CURRENT_SOURCE_DIR}/../mod_meta.json")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${MOD_META_FILE}")
file(READ "${MOD_META_FILE}" MOD_META_JSON)
string(JSON MOD_META_NAME GET "${MOD_META_JSON}" mod_name)
string(JSON MOD_META_VERSION GET "${MOD_META_JSON}" version)
string(JSON MOD_META_AUTHOR GET "${MOD_META_JSON}" author)
string(JSON MOD_META_DESCRIPTION GET "${MOD_META_JSON}" description)
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/src/mod_meta.hpp.in"
    "${CMAKE_CURRENT_BINARY_DIR}/generated/mod_meta.hpp"
    @ONLY
)

include(FetchContent)

# Fetch exact ImGui version used by UE4SS v4.0.0 (#30afe5ff)
FetchContent_Declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG v1.92.1
    GIT_SHALLOW TRUE
)
FetchContent_Declare(
    implot
    GIT_REPOSITORY https://github.com/epezent/implot.git
    GIT_TAG master
    GIT_SHALLOW TRUE
)
FetchContent_Declare(
    fmt
    GIT_REPOSITORY https://github.com/fmtlib/fmt.git
    GIT_TAG 11.2.0
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(imgui implot fmt)

add_library(imgui_core STATIC
    "${imgui_SOURCE_DIR}/imgui.cpp"
    "${imgui_SOURCE_DIR}/imgui_draw.cpp"
    "${imgui_SOURCE_DIR}/imgui_tables.cpp"
    "${imgui_SOURCE_DIR}/imgui_widgets.cpp"
    "${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp"
    "${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp"
    "${implot_SOURCE_DIR}/implot.cpp"
    "${implot_SOURCE_DIR}/implot_items.cpp"
)
target_include_directories(imgui_core PUBLIC
    "${imgui_SOURCE_DIR}"
    "${imgui_SOURCE_DIR}/backends"
    "${implot_SOURCE_DIR}"
)
target_compile_definitions(imgui_core PUBLIC
    IMGUI_IMPL_WIN32_DISABLE_GAMEPAD
)

# Pure C++ core library (testable offline without UE4SS)
add_library(dashboard_core STATIC
    src/metric_store.cpp
    src/base_alias.cpp
    src/dashboard_settings.cpp
)
target_include_directories(dashboard_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
if(MSVC)
    target_compile_options(dashboard_core PRIVATE /W3 /utf-8 /EHsc)
endif()

set(UE4SS_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/RE-UE4SS")
set(UE4SS_IMPORT_LIB "${CMAKE_CURRENT_SOURCE_DIR}/lib/UE4SS.lib")

if(NOT EXISTS "${UE4SS_IMPORT_LIB}")
    message(FATAL_ERROR "Missing ${UE4SS_IMPORT_LIB}. Generate it from UE4SS.dll first.")
endif()

set(TARGET LoggingTrackerDashboard)

add_library(${TARGET} SHARED
    src/dllmain.cpp
    src/dashboard_ui.cpp
    src/icon_cache.cpp
    src/overlay_window.cpp
)

set_target_properties(${TARGET} PROPERTIES
    OUTPUT_NAME "main"
)

target_compile_definitions(${TARGET} PRIVATE
    _UNICODE
    UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
    PLATFORM_WINDOWS
    PLATFORM_MICROSOFT
    UE_GAME
    UE_BUILD_SHIPPING
    HAS_INPUT
    FMT_HEADER_ONLY
)

target_include_directories(${TARGET} PRIVATE
    "${CMAKE_CURRENT_BINARY_DIR}/generated"
    "${CMAKE_CURRENT_SOURCE_DIR}/include_override"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${fmt_SOURCE_DIR}/include"
    "${UE4SS_ROOT}/UE4SS/include"
    "${UE4SS_ROOT}/deps/first/File/include"
    "${UE4SS_ROOT}/deps/first/String/include"
    "${UE4SS_ROOT}/deps/first/Input/include"
    "${UE4SS_ROOT}/deps/first/Helpers/include"
    "${UE4SS_ROOT}/deps/first/Constructs/include"
    "${UE4SS_ROOT}/deps/first/Function/include"
    "${UE4SS_ROOT}/deps/first/MProgram/include"
    "${UE4SS_ROOT}/deps/first/LuaMadeSimple/include"
    "${UE4SS_ROOT}/deps/first/LuaRaw/include"
)

target_link_libraries(${TARGET} PRIVATE
    dashboard_core
    imgui_core
    d3d11
    dxgi
    dcomp
    windowscodecs
    "${UE4SS_IMPORT_LIB}"
)

if(MSVC)
    target_compile_options(${TARGET} PRIVATE /W3 /utf-8 /EHsc)
endif()

add_custom_command(TARGET ${TARGET} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_SOURCE_DIR}/../dlls"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:${TARGET}>" "${CMAKE_CURRENT_SOURCE_DIR}/../dlls/main.dll"
    COMMENT "Copying main.dll to LoggingTracker/dlls/"
)

# Offline verification tool for MetricStore, Downsampling, BaseAliasStore, DashboardSettings, ExportCsv
add_library(test_pinned_bridge_dll SHARED
    src/test_pinned_bridge_dll.cpp
)
target_include_directories(test_pinned_bridge_dll PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
if(MSVC)
    target_compile_options(test_pinned_bridge_dll PRIVATE /W3 /utf-8 /EHsc)
endif()

add_executable(test_metric_store
    src/test_metric_store.cpp
)
target_link_libraries(test_metric_store PRIVATE dashboard_core)
add_dependencies(test_metric_store test_pinned_bridge_dll)
if(MSVC)
    target_compile_options(test_metric_store PRIVATE /W3 /utf-8 /EHsc)
endif()

# Standalone Lua CLI built from UE4SS's exact LuaRaw sources for offline Lua unit tests
file(GLOB LUARAW_TEST_SOURCES "${UE4SS_ROOT}/deps/first/LuaRaw/src/*.c")
list(FILTER LUARAW_TEST_SOURCES EXCLUDE REGEX "luac\\.c$")
add_executable(lua_cli ${LUARAW_TEST_SOURCES})
target_include_directories(lua_cli PRIVATE "${UE4SS_ROOT}/deps/first/LuaRaw/include")
target_compile_definitions(lua_cli PRIVATE RC_LUA_RAW_BUILD_STATIC)
if(MSVC)
    target_compile_options(lua_cli PRIVATE /W0)
endif()
