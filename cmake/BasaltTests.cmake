include(GoogleTest)

function(basalt_test target)
    cmake_parse_arguments(TEST "STRICT" "" "SOURCES;LIBRARIES" ${ARGN})
    add_executable(${target} ${TEST_SOURCES})
    target_link_libraries(${target} PRIVATE ${TEST_LIBRARIES} GTest::gtest_main)
    if(TEST_STRICT)
        basalt_strict_warnings(${target})
    endif()
    gtest_discover_tests(${target})
    basalt_enable_sanitizers(${target})
endfunction()

basalt_test(basalt_tests STRICT
    SOURCES tests/test_matching_engine.cpp
    LIBRARIES basalt_core)
basalt_test(basalt_common_tests STRICT
    SOURCES tests/test_common.cpp
    LIBRARIES basalt_common)
basalt_test(basalt_market_data_tests STRICT
    SOURCES tests/test_market_data.cpp
    LIBRARIES basalt_market_data)
basalt_test(basalt_persistence_tests STRICT
    SOURCES tests/test_persistence.cpp
    LIBRARIES basalt_persistence)
basalt_test(basalt_trading_tests STRICT
    SOURCES tests/test_trading.cpp
    LIBRARIES basalt_trading)
target_compile_definitions(basalt_trading_tests PRIVATE BASALT_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
basalt_test(basalt_strategy_tests STRICT
    SOURCES tests/test_strategy.cpp
    LIBRARIES basalt_strategy)
basalt_test(basalt_multi_instrument_tests STRICT
    SOURCES tests/test_multi_instrument_engine.cpp
    LIBRARIES basalt_core)
basalt_test(basalt_bench_tests STRICT
    SOURCES tests/test_bench.cpp
    LIBRARIES basalt_core)
basalt_test(basalt_backtest_tests STRICT
    SOURCES tests/test_backtest.cpp
    LIBRARIES basalt_backtest)
basalt_test(basalt_mcp_tests STRICT
    SOURCES tests/test_mcp.cpp
    LIBRARIES basalt_mcp nlohmann_json::nlohmann_json)
basalt_test(basalt_http_tests STRICT
    SOURCES tests/test_http_server.cpp tests/test_world_registry.cpp
    LIBRARIES basalt_http nlohmann_json::nlohmann_json)
basalt_test(basalt_research_tests STRICT
    SOURCES tests/test_research_archive.cpp
    LIBRARIES basalt_http nlohmann_json::nlohmann_json)
basalt_test(basalt_platform_tests STRICT
    SOURCES tests/test_platform_runner.cpp tests/test_quote_history.cpp
    LIBRARIES basalt_platform basalt_http nlohmann_json::nlohmann_json)
basalt_test(basalt_economy_tests
    SOURCES tests/test_economy.cpp tests/test_equilibrium.cpp
    LIBRARIES basalt_economy nlohmann_json::nlohmann_json)
target_compile_definitions(basalt_economy_tests PRIVATE BASALT_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
add_test(NAME WorldBenchmark.SettlementCrossesJournalWindow
    COMMAND basalt_world_bench 1 10001 1)
basalt_test(basalt_chronos_tests
    SOURCES tests/test_chronos.cpp tests/test_chronos_protocol.cpp
    LIBRARIES basalt_chronos)
target_link_libraries(basalt_backtest_tests PRIVATE basalt_economy)

if(BASALT_ENABLE_PROCESS_TESTS)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_test(NAME GenesisProcess.StartupAndRecovery
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/genesis_startup_check.py"
            --server "$<TARGET_FILE:basalt_server>")
    add_test(NAME GenesisProcess.WorldRegistryAndResearch
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/genesis_world_registry_check.py"
            --server "$<TARGET_FILE:basalt_server>")
    add_test(NAME GenesisProcess.ResearchArchiveRestart
        COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/research_archive_startup_check.py"
            --server "$<TARGET_FILE:basalt_server>")
    set_tests_properties(GenesisProcess.ResearchArchiveRestart PROPERTIES
        LABELS "integration;sandbox;research" TIMEOUT 240)
    set_tests_properties(GenesisProcess.StartupAndRecovery GenesisProcess.WorldRegistryAndResearch PROPERTIES
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        LABELS "integration;sandbox"
        TIMEOUT 180)

    add_test(NAME PlatformProcess.QuoteHistory
        COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/quote_history_process.py"
            "$<TARGET_FILE:basalt_server>")
    set_tests_properties(PlatformProcess.QuoteHistory PROPERTIES LABELS "integration;research" TIMEOUT 90)

    add_test(NAME EquilibriumResearch.WarningBoundaries
        COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_equilibrium_experiment.py")
    set_tests_properties(EquilibriumResearch.WarningBoundaries PROPERTIES LABELS "research" TIMEOUT 60)

    add_test(NAME AxiomProcess.Collection
        COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/axiom_process.py" "$<TARGET_FILE:basalt_axiom>")
    add_test(NAME AxiomResearch.Analysis
        COMMAND "${Python3_EXECUTABLE}" -B -m unittest discover -s tests -p "test_axiom*.py")
    set_tests_properties(AxiomProcess.Collection AxiomResearch.Analysis PROPERTIES
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" LABELS "integration;research" TIMEOUT 480)

    add_test(NAME ChronosProcess.Replay
        COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/chronos_process.py" "$<TARGET_FILE:basalt_chronos_worker>")
    set_tests_properties(ChronosProcess.Replay PROPERTIES LABELS "integration;research" TIMEOUT 180)
    add_test(NAME ChronosProcess.GeneratedSchedules
        COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/chronos_schedules.py"
            "$<TARGET_FILE:basalt_chronos_worker>" --seeds 64)
    set_tests_properties(ChronosProcess.GeneratedSchedules PROPERTIES LABELS "integration;research" TIMEOUT 480)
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
