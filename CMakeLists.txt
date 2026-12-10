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
pkg_check_modules(SOXR REQUIRED IMPORTED_TARGET soxr)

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

FetchContent_MakeAvailable(spdlog tl_expected nlohmann_json googletest whisper_cpp)

# Core library: ZERO GUI dependencies
add_library(archivist_core STATIC
    core/src/config.cpp
    core/src/audio.cpp
    core/src/transcribe.cpp
    core/src/notes.cpp
    core/src/vault.cpp
    core/src/archivist_core.cpp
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
target_compile_options(archivist_core PRIVATE ${ARCHIVIST_WARN_FLAGS})
target_link_libraries(archivist_core PUBLIC
    spdlog::spdlog
    tl::expected
    nlohmann_json::nlohmann_json
    PkgConfig::SOXR
    OpenSSL::SSL
    OpenSSL::Crypto
    whisper
    Threads::Threads
    ${CMAKE_DL_LIBS}
)

# Headless CLI executable: ZERO GUI libs linked
add_executable(archivist
    ui/src/main.cpp
)
target_compile_options(archivist PRIVATE ${ARCHIVIST_WARN_FLAGS})
target_link_libraries(archivist PRIVATE archivist_core)

if(BUILD_TESTING)
    add_executable(archivist_tests
        tests/test_config.cpp
        tests/test_audio.cpp
        tests/test_transcribe.cpp
        tests/test_notes.cpp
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
