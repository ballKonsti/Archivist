cmake_minimum_required(VERSION 3.24)
project(archivist VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(FetchContent)
include(CTest)

find_package(PkgConfig REQUIRED)
find_package(Threads REQUIRED)
find_package(OpenSSL REQUIRED)
find_package(OpenGL REQUIRED)
pkg_check_modules(SOXR REQUIRED IMPORTED_TARGET soxr)
pkg_check_modules(SDL3 REQUIRED IMPORTED_TARGET sdl3)
pkg_check_modules(SQLITE3 REQUIRED IMPORTED_TARGET sqlite3)
pkg_check_modules(WEBKITGTK REQUIRED IMPORTED_TARGET webkitgtk-6.0 gtk4)

set(ARCHIVIST_WARN_FLAGS
    $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra -Wpedantic -Werror=return-type>
)

# Pinned FetchContent dependencies (see DEPS.md)
FetchContent_Declare(
    spdlog
    GIT_REPOSITORY https://github.com/gabime/spdlog.git
    GIT_TAG v1.15.0
    GIT_SHALLOW TRUE
)
FetchContent_Declare(
    tl_expected
    GIT_REPOSITORY https://github.com/TartanLlama/expected.git
    GIT_TAG v1.1.0
    GIT_SHALLOW TRUE
)
set(EXPECTED_BUILD_TESTS OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.11.3
    GIT_SHALLOW TRUE
)

FetchContent_Declare(
    googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG v1.15.2
    GIT_SHALLOW TRUE
)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
    whisper_cpp
    GIT_REPOSITORY https://github.com/ggml-org/whisper.cpp.git
    GIT_TAG v1.7.6
    GIT_SHALLOW TRUE
)
set(WHISPER_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(WHISPER_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(WHISPER_BUILD_SERVER OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG v1.91.8
    GIT_SHALLOW TRUE
)
FetchContent_Declare(
    implot
    GIT_REPOSITORY https://github.com/epezent/implot.git
    GIT_TAG v0.16
    GIT_SHALLOW TRUE
)

FetchContent_MakeAvailable(spdlog tl_expected nlohmann_json googletest whisper_cpp imgui implot)

# Core library: ZERO GUI dependencies
add_library(archivist_core STATIC
    core/src/config.cpp
    core/src/audio.cpp
    core/src/transcribe.cpp
    core/src/notes.cpp
    core/src/vault.cpp
    core/src/glossary.cpp
    core/src/rag.cpp
    core/src/slides.cpp
    core/src/archivist_core.cpp
    third_party/sqlite-vec.c
)
set_source_files_properties(third_party/sqlite-vec.c PROPERTIES
    COMPILE_DEFINITIONS "SQLITE_CORE=1;SQLITE_VEC_STATIC=1"
    COMPILE_OPTIONS "$<$<C_COMPILER_ID:GNU,Clang>:-Wno-unused-parameter;-Wno-sign-compare;-Wno-unused-function>"
)
target_include_directories(archivist_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/core/include
)
target_include_directories(archivist_core PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party
)
target_compile_definitions(archivist_core PUBLIC
    ARCHIVIST_VERSION="${PROJECT_VERSION}"
    CPPHTTPLIB_OPENSSL_SUPPORT
)
target_compile_options(archivist_core PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:${ARCHIVIST_WARN_FLAGS}>
)
target_link_libraries(archivist_core PUBLIC
    spdlog::spdlog
    tl::expected
    nlohmann_json::nlohmann_json
    PkgConfig::SOXR
    PkgConfig::SQLITE3
    OpenSSL::SSL
    OpenSSL::Crypto
    whisper
    Threads::Threads
    ${CMAKE_DL_LIBS}
)

# Headless CLI + native btop-style TUI executable: ZERO GUI libs linked
add_executable(archivist
    ui/src/main.cpp
    ui/src/tui.cpp
)
target_include_directories(archivist PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/ui/include
)
target_compile_options(archivist PRIVATE ${ARCHIVIST_WARN_FLAGS})
target_link_libraries(archivist PRIVATE archivist_core)

# ImGui + ImPlot static library for GUI target only
add_library(archivist_imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp
    ${implot_SOURCE_DIR}/implot.cpp
    ${implot_SOURCE_DIR}/implot_items.cpp
)
target_include_directories(archivist_imgui PUBLIC
    ${imgui_SOURCE_DIR}
    ${imgui_SOURCE_DIR}/backends
    ${implot_SOURCE_DIR}
)
target_link_libraries(archivist_imgui PUBLIC
    PkgConfig::SDL3
    OpenGL::GL
)

# Native SDL3 + ImGui + ImPlot GUI executable
add_executable(archivist-gui
    ui/src/gui_main.cpp
    ui/src/app_ui.cpp
)
target_include_directories(archivist-gui PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/ui/include
)
target_compile_options(archivist-gui PRIVATE ${ARCHIVIST_WARN_FLAGS})
target_link_libraries(archivist-gui PRIVATE
    archivist_core
    archivist_imgui
)

# Native WebKitGTK 6.0 WebView executable
add_executable(archivist-webview
    ui/src/webview_main.cpp
)
target_include_directories(archivist-webview PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/ui/include
)
target_compile_options(archivist-webview PRIVATE ${ARCHIVIST_WARN_FLAGS})
target_link_libraries(archivist-webview PRIVATE
    archivist_core
    PkgConfig::WEBKITGTK
)

if(BUILD_TESTING)
    add_executable(archivist_tests
        tests/test_config.cpp
        tests/test_audio.cpp
        tests/test_transcribe.cpp
        tests/test_notes.cpp
        tests/test_context.cpp
    )
    target_include_directories(archivist_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party
    )
    target_compile_options(archivist_tests PRIVATE ${ARCHIVIST_WARN_FLAGS})
    target_link_libraries(archivist_tests PRIVATE
        archivist_core
        GTest::gtest_main
    )
    include(GoogleTest)
    gtest_discover_tests(archivist_tests)
endif()

install(TARGETS archivist archivist-gui archivist-webview RUNTIME DESTINATION bin)

set(CPACK_PACKAGE_NAME "archivist")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_VENDOR "Archivist")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "100% local C++20 lecture capture, Whisper ASR, and Obsidian note generator")
set(CPACK_GENERATOR "TGZ")
include(CPack)
