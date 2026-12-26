cmake_minimum_required(VERSION 3.20)
project(BASALT VERSION 1.0.0 LANGUAGES CXX)

set(BASALT_GIT_REVISION "unknown")
set(BASALT_GIT_WORKTREE_DIRTY "true")
find_package(Git QUIET)
if(GIT_FOUND)
    execute_process(COMMAND ${GIT_EXECUTABLE} rev-parse --short HEAD
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        OUTPUT_VARIABLE BASALT_GIT_REVISION OUTPUT_STRIP_TRAILING_WHITESPACE
        RESULT_VARIABLE BASALT_GIT_REVISION_RESULT)
    execute_process(COMMAND ${GIT_EXECUTABLE} status --porcelain
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        OUTPUT_VARIABLE BASALT_GIT_STATUS OUTPUT_STRIP_TRAILING_WHITESPACE
        RESULT_VARIABLE BASALT_GIT_STATUS_RESULT)
    if(NOT BASALT_GIT_REVISION_RESULT EQUAL 0)
        set(BASALT_GIT_REVISION "unknown")
    endif()
    if(BASALT_GIT_STATUS_RESULT EQUAL 0)
        if(BASALT_GIT_STATUS STREQUAL "")
            set(BASALT_GIT_WORKTREE_DIRTY "false")
        else()
            set(BASALT_GIT_WORKTREE_DIRTY "true")
        endif()
    endif()
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(BASALT_ENABLE_SANITIZERS "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(BASALT_ENABLE_TSAN "Enable ThreadSanitizer on supported Clang/GCC platforms" OFF)
option(BASALT_ENABLE_FUZZERS "Build Clang libFuzzer harnesses" OFF)
option(BASALT_ENABLE_PROCESS_TESTS "Run Python Sandbox process integration tests through CTest" OFF)

if(BASALT_ENABLE_SANITIZERS AND BASALT_ENABLE_TSAN)
    message(FATAL_ERROR "BASALT_ENABLE_SANITIZERS and BASALT_ENABLE_TSAN cannot be enabled together")
endif()
if(BASALT_ENABLE_TSAN AND WIN32)
    message(FATAL_ERROR "BASALT_ENABLE_TSAN requires a supported non-Windows Clang/GCC toolchain")
endif()
if(BASALT_ENABLE_FUZZERS)
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        message(FATAL_ERROR "BASALT_ENABLE_FUZZERS requires Clang with libFuzzer support")
    endif()
    if(WIN32)
        message(FATAL_ERROR "BASALT_ENABLE_FUZZERS currently requires a non-Windows Clang libFuzzer runtime")
    endif()
    if(BASALT_ENABLE_TSAN)
        message(FATAL_ERROR "libFuzzer's AddressSanitizer mode cannot be combined with ThreadSanitizer")
    endif()
    set(BASALT_ENABLE_SANITIZERS ON)
endif()

function(basalt_enable_sanitizers target)
    if(NOT BASALT_ENABLE_SANITIZERS AND NOT BASALT_ENABLE_TSAN)
        return()
    endif()
    if(BASALT_ENABLE_TSAN)
        if(WIN32 OR NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
            message(FATAL_ERROR "BASALT_ENABLE_TSAN requires a supported non-Windows Clang/GCC toolchain")
        endif()
        target_compile_options(${target} PRIVATE -fsanitize=thread -fno-omit-frame-pointer)
        target_link_options(${target} PRIVATE -fsanitize=thread)
    elseif(MSVC)
        target_compile_options(${target} PRIVATE /fsanitize=address)
        target_link_options(${target} PRIVATE /fsanitize=address)
    elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
        target_compile_options(${target} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
        target_link_options(${target} PRIVATE -fsanitize=address,undefined)
    else()
        message(FATAL_ERROR "BASALT_ENABLE_SANITIZERS is unsupported by ${CMAKE_CXX_COMPILER_ID}")
    endif()
    if(BASALT_ENABLE_FUZZERS)
        target_compile_options(${target} PRIVATE -fsanitize=fuzzer-no-link)
        target_link_options(${target} PRIVATE -fsanitize=fuzzer-no-link)
    endif()
endfunction()

include(FetchContent)
set(FETCHCONTENT_QUIET OFF)
set(FETCHCONTENT_UPDATES_DISCONNECTED ON)
if(WIN32 AND MSVC)
    set(gtest_force_shared_crt ON CACHE BOOL "Use the shared MSVC runtime" FORCE)
endif()

# Dependency declarations are shared with the later test and server phases.
FetchContent_Declare(googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    # Immutable upstream commit for release v1.14.0.
    GIT_TAG f8d7d77c06936315286eb55f8de22cd23c188571
    GIT_SHALLOW TRUE)
FetchContent_Declare(httplib
    GIT_REPOSITORY https://github.com/yhirose/cpp-httplib.git
    # Immutable upstream commit for security-reviewed release v0.58.0.
    GIT_TAG 4f3f9ef19be83ae97a5d9a059432dc00e445b7ab
    GIT_SHALLOW TRUE)
FetchContent_Declare(nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    # Immutable upstream commit for release v3.11.3.
    GIT_TAG 9cca280a4d0ccf0c08f47a99aa71d1b0e52f8d03
    GIT_SHALLOW TRUE)

FetchContent_MakeAvailable(googletest)
FetchContent_MakeAvailable(httplib nlohmann_json)
if(BASALT_ENABLE_SANITIZERS OR BASALT_ENABLE_TSAN)
    # Keep Clang's sanitizer-related linker annotations consistent between the
    # application and GoogleTest objects on Windows.
    foreach(test_support_target gtest gtest_main gmock gmock_main)
        if(TARGET ${test_support_target})
            basalt_enable_sanitizers(${test_support_target})
        endif()
    endforeach()
endif()
if(NOT MSVC)
    # GoogleTest enables extra diagnostics that report warnings in its own upstream source.
    target_compile_options(gtest PRIVATE -Wno-undef -Wno-character-conversion)
    target_compile_options(gtest_main PRIVATE -Wno-undef -Wno-character-conversion)
    target_compile_options(gmock PRIVATE -Wno-undef -Wno-character-conversion)
    target_compile_options(gmock_main PRIVATE -Wno-undef -Wno-character-conversion)
endif()

add_library(basalt_core STATIC
    src/core/types.cpp
    src/core/order_book.cpp
    src/core/matching_engine.cpp
    src/core/multi_instrument_engine.cpp
    src/core/arena_order_book.cpp
    src/core/vector_order_book.cpp
    src/bench/workload_generator.cpp
    src/bench/benchmark_runner.cpp
)
target_include_directories(basalt_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(basalt_core PUBLIC cxx_std_20)
if(MSVC)
    target_compile_options(basalt_core PRIVATE /W4 /WX)
else()
    target_compile_options(basalt_core PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
basalt_enable_sanitizers(basalt_core)

add_library(basalt_common INTERFACE)
target_include_directories(basalt_common INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(basalt_common INTERFACE cxx_std_20)

add_library(basalt_market_data STATIC
    src/market_data/types.cpp
    src/market_data/instrument_master.cpp
    src/market_data/event_bus.cpp
    src/market_data/pipeline.cpp
    src/market_data/providers.cpp
)
target_include_directories(basalt_market_data PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(basalt_market_data PUBLIC basalt_common PRIVATE nlohmann_json::nlohmann_json)
target_compile_features(basalt_market_data PUBLIC cxx_std_20)
if(MSVC)
    target_compile_options(basalt_market_data PRIVATE /W4 /WX)
else()
    target_compile_options(basalt_market_data PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
basalt_enable_sanitizers(basalt_market_data)
target_link_libraries(basalt_core PRIVATE basalt_market_data)

add_library(basalt_persistence STATIC
    src/persistence/storage_io.cpp
    src/persistence/event_log.cpp
    src/persistence/checkpoint.cpp
    src/persistence/replay.cpp
    src/persistence/catalog.cpp
    src/persistence/history.cpp
)
target_include_directories(basalt_persistence PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(basalt_persistence PUBLIC basalt_common PRIVATE nlohmann_json::nlohmann_json)
target_compile_features(basalt_persistence PUBLIC cxx_std_20)
if(MSVC)
    target_compile_options(basalt_persistence PRIVATE /W4 /WX)
else()
    target_compile_options(basalt_persistence PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
basalt_enable_sanitizers(basalt_persistence)

add_library(basalt_trading STATIC
    src/trading/risk.cpp
    src/trading/execution.cpp
    src/trading/ledger.cpp
)
target_include_directories(basalt_trading PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(basalt_trading PUBLIC basalt_common basalt_market_data basalt_persistence basalt_core PRIVATE nlohmann_json::nlohmann_json)
target_compile_features(basalt_trading PUBLIC cxx_std_20)
if(MSVC)
    target_compile_options(basalt_trading PRIVATE /W4 /WX)
else()
    target_compile_options(basalt_trading PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
basalt_enable_sanitizers(basalt_trading)

add_library(basalt_strategy STATIC
    src/strategy/indicators.cpp
    src/strategy/runtime.cpp
    src/strategy/builtins.cpp
)
target_include_directories(basalt_strategy PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(basalt_strategy PUBLIC basalt_common basalt_market_data basalt_trading)
target_compile_features(basalt_strategy PUBLIC cxx_std_20)
if(MSVC)
    target_compile_options(basalt_strategy PRIVATE /W4 /WX)
else()
    target_compile_options(basalt_strategy PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
basalt_enable_sanitizers(basalt_strategy)

add_library(basalt_backtest STATIC
    src/backtest/backtest.cpp
    src/backtest/analytics.cpp
    src/backtest/replay.cpp
    src/backtest/sandbox_history.cpp
)
target_include_directories(basalt_backtest PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(basalt_backtest PUBLIC basalt_common basalt_strategy basalt_trading basalt_persistence
                      PRIVATE nlohmann_json::nlohmann_json)
target_compile_definitions(basalt_backtest PRIVATE
    BASALT_GIT_REVISION="${BASALT_GIT_REVISION}"
    BASALT_GIT_WORKTREE_DIRTY=${BASALT_GIT_WORKTREE_DIRTY})
target_compile_features(basalt_backtest PUBLIC cxx_std_20)
if(MSVC)
    target_compile_options(basalt_backtest PRIVATE /W4 /WX)
else()
    target_compile_options(basalt_backtest PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
basalt_enable_sanitizers(basalt_backtest)

add_library(basalt_platform STATIC src/platform/platform_runner.cpp)
target_include_directories(basalt_platform PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(basalt_platform PUBLIC basalt_common basalt_market_data basalt_strategy basalt_trading)
target_compile_features(basalt_platform PUBLIC cxx_std_20)
if(MSVC)
    target_compile_options(basalt_platform PRIVATE /W4 /WX)
else()
    target_compile_options(basalt_platform PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
basalt_enable_sanitizers(basalt_platform)

enable_testing()
add_executable(basalt_tests tests/test_matching_engine.cpp)
target_link_libraries(basalt_tests PRIVATE basalt_core GTest::gtest_main)
if(MSVC)
    target_compile_options(basalt_tests PRIVATE /W4 /WX)
else()
    target_compile_options(basalt_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
include(GoogleTest)
gtest_discover_tests(basalt_tests)
basalt_enable_sanitizers(basalt_tests)

add_executable(basalt_common_tests tests/test_common.cpp)
target_link_libraries(basalt_common_tests PRIVATE basalt_common GTest::gtest_main)
if(MSVC)
    target_compile_options(basalt_common_tests PRIVATE /W4 /WX)
else()
    target_compile_options(basalt_common_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(basalt_common_tests)
basalt_enable_sanitizers(basalt_common_tests)

add_executable(basalt_market_data_tests tests/test_market_data.cpp)
target_link_libraries(basalt_market_data_tests PRIVATE basalt_market_data GTest::gtest_main)
if(MSVC)
    target_compile_options(basalt_market_data_tests PRIVATE /W4 /WX)
else()
    target_compile_options(basalt_market_data_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(basalt_market_data_tests)
basalt_enable_sanitizers(basalt_market_data_tests)

add_executable(basalt_persistence_tests tests/test_persistence.cpp)
target_link_libraries(basalt_persistence_tests PRIVATE basalt_persistence GTest::gtest_main)
if(MSVC)
    target_compile_options(basalt_persistence_tests PRIVATE /W4 /WX)
else()
    target_compile_options(basalt_persistence_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(basalt_persistence_tests)
basalt_enable_sanitizers(basalt_persistence_tests)

add_executable(basalt_trading_tests tests/test_trading.cpp)
target_link_libraries(basalt_trading_tests PRIVATE basalt_trading GTest::gtest_main)
target_compile_definitions(basalt_trading_tests PRIVATE BASALT_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
if(MSVC)
    target_compile_options(basalt_trading_tests PRIVATE /W4 /WX)
else()
    target_compile_options(basalt_trading_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(basalt_trading_tests)
basalt_enable_sanitizers(basalt_trading_tests)

add_executable(basalt_strategy_tests tests/test_strategy.cpp)
target_link_libraries(basalt_strategy_tests PRIVATE basalt_strategy GTest::gtest_main)
if(MSVC)
    target_compile_options(basalt_strategy_tests PRIVATE /W4 /WX)
else()
    target_compile_options(basalt_strategy_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(basalt_strategy_tests)
basalt_enable_sanitizers(basalt_strategy_tests)

add_executable(basalt_multi_instrument_tests tests/test_multi_instrument_engine.cpp)
target_link_libraries(basalt_multi_instrument_tests PRIVATE basalt_core GTest::gtest_main)
if(MSVC)
    target_compile_options(basalt_multi_instrument_tests PRIVATE /W4 /WX)
else()
    target_compile_options(basalt_multi_instrument_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(basalt_multi_instrument_tests)
basalt_enable_sanitizers(basalt_multi_instrument_tests)

add_executable(basalt_bench_tests tests/test_bench.cpp)
target_link_libraries(basalt_bench_tests PRIVATE basalt_core GTest::gtest_main)
if(MSVC)
    target_compile_options(basalt_bench_tests PRIVATE /W4 /WX)
else()
    target_compile_options(basalt_bench_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(basalt_bench_tests)
basalt_enable_sanitizers(basalt_bench_tests)

add_executable(basalt_backtest_tests tests/test_backtest.cpp)
target_link_libraries(basalt_backtest_tests PRIVATE basalt_backtest GTest::gtest_main)
if(MSVC)
    target_compile_options(basalt_backtest_tests PRIVATE /W4 /WX)
else()
    target_compile_options(basalt_backtest_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(basalt_backtest_tests)
basalt_enable_sanitizers(basalt_backtest_tests)

add_library(basalt_app STATIC src/server/simulation_facade.cpp src/server/request_guard.cpp)
target_include_directories(basalt_app PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(basalt_app PUBLIC basalt_core)
target_compile_features(basalt_app PUBLIC cxx_std_20)
if(MSVC)
    target_compile_options(basalt_app PRIVATE /W4 /WX)
else()
    target_compile_options(basalt_app PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
basalt_enable_sanitizers(basalt_app)

add_library(basalt_mcp STATIC src/server/mcp_server.cpp)
target_include_directories(basalt_mcp PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(basalt_mcp PUBLIC basalt_app basalt_backtest PRIVATE nlohmann_json::nlohmann_json httplib::httplib)
if(WIN32)
    target_link_libraries(basalt_mcp PUBLIC ws2_32)
endif()
target_compile_definitions(basalt_mcp PRIVATE
    BASALT_GIT_REVISION="${BASALT_GIT_REVISION}"
    BASALT_GIT_WORKTREE_DIRTY=${BASALT_GIT_WORKTREE_DIRTY}
    CPPHTTPLIB_REQUEST_URI_MAX_LENGTH=4096
    CPPHTTPLIB_HEADER_MAX_LENGTH=4096
    CPPHTTPLIB_HEADER_MAX_COUNT=64)
target_compile_features(basalt_mcp PUBLIC cxx_std_20)
if(MSVC)
    target_compile_options(basalt_mcp PRIVATE /W4 /WX)
else()
    target_compile_options(basalt_mcp PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
basalt_enable_sanitizers(basalt_mcp)

add_executable(basalt_mcp_tests tests/test_mcp.cpp)
target_link_libraries(basalt_mcp_tests PRIVATE basalt_mcp nlohmann_json::nlohmann_json GTest::gtest_main)
if(MSVC)
    target_compile_options(basalt_mcp_tests PRIVATE /W4 /WX)
else()
    target_compile_options(basalt_mcp_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(basalt_mcp_tests)
basalt_enable_sanitizers(basalt_mcp_tests)

add_executable(basalt_bench src/bench/main_bench.cpp)
target_link_libraries(basalt_bench PRIVATE basalt_core basalt_persistence)
if(MSVC)
    target_compile_options(basalt_bench PRIVATE /W4 /WX)
else()
    target_compile_options(basalt_bench PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
basalt_enable_sanitizers(basalt_bench)

file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/generated")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
             "${CMAKE_CURRENT_SOURCE_DIR}/web/index.html"
             "${CMAKE_CURRENT_SOURCE_DIR}/web/legacy.css"
             "${CMAKE_CURRENT_SOURCE_DIR}/web/legacy.js")
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/web/index.html" BASALT_WEB_HTML)
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/web/legacy.css" BASALT_WEB_LEGACY_CSS)
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/web/legacy.js" BASALT_WEB_LEGACY_JS)
configure_file(src/server/embedded_ui.hpp.in
               "${CMAKE_CURRENT_BINARY_DIR}/generated/basalt_embedded_ui.hpp" @ONLY)

add_library(basalt_http STATIC src/server/http_server.cpp src/server/http_errors.cpp src/server/research_archive.cpp src/server/research_import.cpp
                              src/server/http_validation.cpp)
target_include_directories(basalt_http PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
                           PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_compile_definitions(basalt_http PRIVATE
    BASALT_FRONTEND_DIST_DIR="${CMAKE_CURRENT_SOURCE_DIR}/web/app")
target_compile_definitions(basalt_http PUBLIC
    CPPHTTPLIB_REQUEST_URI_MAX_LENGTH=4096
    CPPHTTPLIB_HEADER_MAX_LENGTH=4096
    CPPHTTPLIB_HEADER_MAX_COUNT=64)
target_link_libraries(basalt_http PUBLIC basalt_app basalt_platform httplib::httplib PRIVATE nlohmann_json::nlohmann_json)
if(WIN32)
    target_link_libraries(basalt_http PUBLIC ws2_32)
endif()
target_compile_features(basalt_http PUBLIC cxx_std_20)
if(MSVC)
    target_compile_options(basalt_http PRIVATE /W4 /WX)
else()
    target_compile_options(basalt_http PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
basalt_enable_sanitizers(basalt_http)

add_executable(basalt_http_tests tests/test_http_server.cpp)
target_link_libraries(basalt_http_tests PRIVATE basalt_http nlohmann_json::nlohmann_json GTest::gtest_main)
if(MSVC)
    target_compile_options(basalt_http_tests PRIVATE /W4 /WX)
else()
    target_compile_options(basalt_http_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(basalt_http_tests)
basalt_enable_sanitizers(basalt_http_tests)

if(BASALT_ENABLE_FUZZERS)
    function(basalt_add_fuzzer target source)
        add_executable(${target} ${source})
        target_compile_options(${target} PRIVATE -fsanitize=fuzzer,address,undefined -fno-omit-frame-pointer)
        target_link_options(${target} PRIVATE -fsanitize=fuzzer,address,undefined)
    endfunction()

    basalt_add_fuzzer(basalt_fuzz_event_log fuzz/fuzz_event_log.cpp)
    target_link_libraries(basalt_fuzz_event_log PRIVATE basalt_persistence)

    basalt_add_fuzzer(basalt_fuzz_csv fuzz/fuzz_csv.cpp)
    target_link_libraries(basalt_fuzz_csv PRIVATE basalt_persistence)

    basalt_add_fuzzer(basalt_fuzz_jsonl fuzz/fuzz_jsonl.cpp)
    target_link_libraries(basalt_fuzz_jsonl PRIVATE basalt_market_data)

    basalt_add_fuzzer(basalt_fuzz_order_book fuzz/fuzz_order_book.cpp)
    target_link_libraries(basalt_fuzz_order_book PRIVATE basalt_core)

    basalt_add_fuzzer(basalt_fuzz_json fuzz/fuzz_json.cpp)
    target_link_libraries(basalt_fuzz_json PRIVATE nlohmann_json::nlohmann_json)

    basalt_add_fuzzer(basalt_fuzz_mcp fuzz/fuzz_mcp.cpp)
    target_link_libraries(basalt_fuzz_mcp PRIVATE basalt_mcp)

    basalt_add_fuzzer(basalt_fuzz_http_validation fuzz/fuzz_http_validation.cpp)
    target_link_libraries(basalt_fuzz_http_validation PRIVATE basalt_http nlohmann_json::nlohmann_json)
endif()

add_executable(basalt_platform_tests tests/test_platform_runner.cpp)
target_link_libraries(basalt_platform_tests PRIVATE basalt_platform basalt_http nlohmann_json::nlohmann_json GTest::gtest_main)
if(MSVC)
    target_compile_options(basalt_platform_tests PRIVATE /W4 /WX)
else()
    target_compile_options(basalt_platform_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
gtest_discover_tests(basalt_platform_tests)
basalt_enable_sanitizers(basalt_platform_tests)

add_executable(basalt_server src/server/main_server.cpp)
target_compile_definitions(basalt_server PRIVATE
    BASALT_GIT_REVISION="${BASALT_GIT_REVISION}"
    BASALT_GIT_WORKTREE_DIRTY=${BASALT_GIT_WORKTREE_DIRTY})
target_link_libraries(basalt_server PRIVATE basalt_http basalt_mcp nlohmann_json::nlohmann_json)
if(WIN32)
    target_link_libraries(basalt_server PRIVATE ws2_32)
endif()
if(MSVC)
    target_compile_options(basalt_server PRIVATE /W4 /WX)
else()
    target_compile_options(basalt_server PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
basalt_enable_sanitizers(basalt_server)

if(BASALT_ENABLE_PROCESS_TESTS)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_test(NAME GenesisProcess.StartupAndRecovery
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/genesis_startup_check.py"
            --server "$<TARGET_FILE:basalt_server>")
    add_test(NAME GenesisProcess.WorldRegistryAndResearch
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/genesis_world_registry_check.py"
            --server "$<TARGET_FILE:basalt_server>")
    set_tests_properties(GenesisProcess.StartupAndRecovery GenesisProcess.WorldRegistryAndResearch PROPERTIES
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        LABELS "integration;sandbox"
        TIMEOUT 180)
endif()

add_executable(basalt_demo examples/platform_demo.cpp)
target_link_libraries(basalt_demo PRIVATE basalt_platform)
if(MSVC)
    target_compile_options(basalt_demo PRIVATE /W4 /WX)
else()
    target_compile_options(basalt_demo PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
basalt_enable_sanitizers(basalt_demo)

add_executable(basalt_portfolio_backtest_demo examples/portfolio_backtest_demo.cpp)
target_link_libraries(basalt_portfolio_backtest_demo PRIVATE basalt_backtest)
if(MSVC)
    target_compile_options(basalt_portfolio_backtest_demo PRIVATE /W4 /WX)
else()
    target_compile_options(basalt_portfolio_backtest_demo PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
basalt_enable_sanitizers(basalt_portfolio_backtest_demo)

add_executable(basalt_market_bus_benchmark examples/market_bus_benchmark.cpp)
target_link_libraries(basalt_market_bus_benchmark PRIVATE basalt_market_data)
if(MSVC)
    target_compile_options(basalt_market_bus_benchmark PRIVATE /W4 /WX)
else()
    target_compile_options(basalt_market_bus_benchmark PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
basalt_enable_sanitizers(basalt_market_bus_benchmark)

add_executable(basalt_spsc_ring_benchmark examples/spsc_ring_benchmark.cpp)
target_link_libraries(basalt_spsc_ring_benchmark PRIVATE basalt_common)
if(MSVC)
    target_compile_options(basalt_spsc_ring_benchmark PRIVATE /W4 /WX)
else()
    target_compile_options(basalt_spsc_ring_benchmark PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()


add_library(basalt_economy STATIC src/economy/world.cpp src/economy/exchange_world.cpp src/economy/checkpoint.cpp src/economy/durable_world.cpp src/economy/private_storage.cpp src/economy/paced_world.cpp)
target_sources(basalt_economy PRIVATE src/economy/operations.cpp)
target_link_libraries(basalt_economy PUBLIC basalt_common basalt_core basalt_persistence PRIVATE nlohmann_json::nlohmann_json)
add_executable(basalt_world_bench src/bench/world_bench.cpp)
target_link_libraries(basalt_world_bench PRIVATE basalt_economy)
if(MSVC)
    target_compile_options(basalt_world_bench PRIVATE /W4 /WX)
else()
    target_compile_options(basalt_world_bench PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
basalt_enable_sanitizers(basalt_world_bench)
add_executable(basalt_axiom src/axiom/main.cpp)
target_link_libraries(basalt_axiom PRIVATE basalt_economy nlohmann_json::nlohmann_json)
target_compile_definitions(basalt_axiom PRIVATE
    AXIOM_BUILD="${CMAKE_CXX_COMPILER_ID}-${CMAKE_CXX_COMPILER_VERSION}-$<CONFIG>-${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_PROCESSOR}")
if(MSVC)
    target_compile_options(basalt_axiom PRIVATE /W4 /WX)
else()
    target_compile_options(basalt_axiom PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
basalt_enable_sanitizers(basalt_axiom)
if(BASALT_ENABLE_PROCESS_TESTS)
    add_test(NAME AxiomProcess.Collection
        COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/axiom_process.py" "$<TARGET_FILE:basalt_axiom>")
    add_test(NAME AxiomResearch.Analysis
        COMMAND "${Python3_EXECUTABLE}" -B -m unittest discover -s tests -p "test_axiom*.py")
    set_tests_properties(AxiomProcess.Collection AxiomResearch.Analysis PROPERTIES
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" LABELS "integration;research" TIMEOUT 480)
endif()
target_link_libraries(basalt_http PUBLIC basalt_economy PRIVATE basalt_backtest)
target_link_libraries(basalt_backtest_tests PRIVATE basalt_economy)
if(WIN32)
    target_link_libraries(basalt_economy PRIVATE advapi32)
    target_link_libraries(basalt_axiom PRIVATE psapi)
endif()
target_compile_features(basalt_economy PUBLIC cxx_std_20)
basalt_enable_sanitizers(basalt_economy)
add_executable(basalt_economy_tests tests/test_economy.cpp tests/test_equilibrium.cpp)
target_link_libraries(basalt_economy_tests PRIVATE basalt_economy nlohmann_json::nlohmann_json GTest::gtest_main)
gtest_discover_tests(basalt_economy_tests)
basalt_enable_sanitizers(basalt_economy_tests)

# The full receipt-ceiling regression is deliberately invoked separately.
add_executable(basalt_chronos_capacity EXCLUDE_FROM_ALL tests/chronos_capacity.cpp)
target_link_libraries(basalt_chronos_capacity PRIVATE basalt_economy)
basalt_enable_sanitizers(basalt_chronos_capacity)

add_library(basalt_chronos STATIC src/chronos/simulation.cpp src/chronos/protocol.cpp
    src/chronos/trace.cpp src/chronos/replay.cpp)
target_link_libraries(basalt_chronos PUBLIC basalt_economy nlohmann_json::nlohmann_json)
target_link_libraries(basalt_http PRIVATE basalt_chronos)
if(MSVC)
    target_compile_options(basalt_chronos PRIVATE /W4 /WX)
else()
    target_compile_options(basalt_chronos PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
basalt_enable_sanitizers(basalt_chronos)

add_executable(basalt_chronos_worker src/chronos/main.cpp)
target_link_libraries(basalt_chronos_worker PRIVATE basalt_chronos)
basalt_enable_sanitizers(basalt_chronos_worker)
if(BASALT_ENABLE_PROCESS_TESTS)
    add_test(NAME ChronosProcess.Replay
        COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/chronos_process.py" "$<TARGET_FILE:basalt_chronos_worker>")
    set_tests_properties(ChronosProcess.Replay PROPERTIES LABELS "integration;research" TIMEOUT 180)
    add_test(NAME ChronosProcess.Archive
        COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/nexus_archive.py" "$<TARGET_FILE:basalt_chronos_worker>")
    set_tests_properties(ChronosProcess.Archive PROPERTIES LABELS "integration;research" TIMEOUT 180)
    add_test(NAME ChronosProcess.PairedCampaign
        COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/nexus_campaign.py" "$<TARGET_FILE:basalt_chronos_worker>")
    add_test(NAME ChronosProcess.Statistics
        COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/nexus_stats.py")
    # Instrumented replay can exceed the production HTTP deadline. Keep the
    # full operating horizon and cover every issuer with a smaller population.
    set(chronos_parity_options)
    if(BASALT_ENABLE_SANITIZERS OR BASALT_ENABLE_TSAN)
        list(APPEND chronos_parity_options --instrumented)
    endif()
    add_test(NAME ChronosProcess.DesktopParity
        COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/nexus_desktop.py"
            "$<TARGET_FILE:basalt_server>" "$<TARGET_FILE:basalt_chronos_worker>" ${chronos_parity_options})
    set_tests_properties(ChronosProcess.PairedCampaign ChronosProcess.Statistics ChronosProcess.DesktopParity
        PROPERTIES LABELS "integration;research" TIMEOUT 240)
endif()

add_executable(basalt_chronos_queue EXCLUDE_FROM_ALL bench/chronos_queue.cpp)
target_link_libraries(basalt_chronos_queue PRIVATE basalt_chronos)
basalt_enable_sanitizers(basalt_chronos_queue)

add_executable(basalt_chronos_fanout EXCLUDE_FROM_ALL bench/chronos_fanout.cpp)
target_link_libraries(basalt_chronos_fanout PRIVATE basalt_chronos)
basalt_enable_sanitizers(basalt_chronos_fanout)

add_executable(basalt_chronos_tests tests/test_chronos.cpp tests/test_chronos_protocol.cpp)
target_link_libraries(basalt_chronos_tests PRIVATE basalt_chronos GTest::gtest_main)
gtest_discover_tests(basalt_chronos_tests)
basalt_enable_sanitizers(basalt_chronos_tests)
