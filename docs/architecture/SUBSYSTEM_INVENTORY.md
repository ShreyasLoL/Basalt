# Subsystem inventory — preliminary

Scope and evidence limitations: see BASALT_CURRENT_STATE.md. Counts below are nonblank lines measured with PowerShell `Get-Content | Measure-Object -Line` over Git-tracked source files, not coverage or total physical lines. Generated/build/vendor trees excluded. No tests run.

| Subsystem | Approximate lines | Evidence and responsibility |
|---|---:|---|
| `src/core` | 1,658 | Legacy and advanced order matching; map/list, arena and vector books; `include/basalt/core` |
| `src/market_data` | 1,323 | Providers, instrument master, pipeline and event bus |
| `src/persistence` | 938 | Frames, checkpoint, replay, catalog and history |
| `src/trading` | 1,529 | Risk, execution and portfolio ledger |
| `src/strategy` | 1,058 | Indicators, runtime and built-in strategies |
| `src/backtest` | 1,573 | Replay, backtesting, analytics |
| `src/platform` | 505 | Synchronous synthetic paper runner |
| `src/server` | 2,336 | HTTP, MCP, facade and validation |
| `src/bench` | 850 | Benchmarks and workloads |
| `include/basalt` | 3,155 | Public C++ headers |
| `frontend/src` | 3,972 | React/TypeScript workstation |
| `tests` | ~5,000 | Twelve C++ files; 182 `TEST`/`TEST_F` declarations. React tests separately |

CMake targets include `basalt_server`, `basalt_bench`, `basalt_demo`, `basalt_portfolio_backtest_demo`, `basalt_spsc_ring_benchmark`, test executables and optional fuzzers (`CMakeLists.txt`). Frontend scripts build/typecheck/test using TypeScript, Vite and Vitest (`frontend/package.json`). FetchContent pins GoogleTest, cpp-httplib and nlohmann/json. `web/` is the legacy UI; `HttpServer::ui_html` selects built frontend when configured, else searches for legacy HTML, else embedded legacy (`src/server/http_server.cpp:244`). `build*` directories are build outputs, `dependencies` and `kraken` were not audited as production components. Existing `docs/*.seed.md` are seed documents; documentation accuracy has not been systematically verified. `docs/API_SPEC.md` describes a wider interface than routes implemented in the currently inspected gateway, so route declarations alone are not availability evidence.
