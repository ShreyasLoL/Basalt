# Project Monolith verification · 29 November 2026

The workstation now keeps the active symbol, quote provenance and session mode visible where operators use them. Chart history, order queues and measured results use local controls. A withdrawn bid remains unavailable when an older REST snapshot arrives.

## Starting point and design decisions

The program started on `main` at `814400b`, even with the local origin/main reference and with an empty index. The prior 40-commit modernization already implemented routing, order validation, dataset selection, request IDs, bounded stream reconciliation and chart cleanup. The existing .gitignore edit, skill directories, DESIGN.md, Kraken reference material, docs/.mcp.json and skills lockfile were outside this change.

The design-taste-frontend, frontend-design-pro and break-ui guidance informed density, native controls and narrow-screen stress testing. The repository's design alignment and API contracts governed financial labels and simulation boundaries. Three rendered compositions tested a compact industrial shell, a dense exchange table and a research configuration/results split. The selected design combines their relevant features. The public reference set included Linear, Kraken Pro, TradingView, Grafana, QuantConnect and Bloomberg Professional. The local workstation and its measured data provided the acceptance baseline.

Graphite surfaces and fine borders group related values. A smaller sans-serif heading leaves space for the quote, account or result. Tabular figures align for comparison. Lavender denotes interactive controls. Sides, risk and feed quality retain text labels alongside color. The rail groups 17 routes by task, and narrow screens use a native workspace picker. Metric bands use definition lists. The only general press motion is a small translation subject to reduced-motion preferences.

## Workspaces

Every row below was opened at seven widths and captured at 1440 × 900. Screenshots reflect the local synthetic gateway session. The browser checks also cover a populated chart and phone layouts.

| Workspace | Change and preserved behavior | Verification or dependency |
| --- | --- | --- |
| Overview | Grouped quote metrics, distinguished retained data, sourced spread from the quote and added a three-level preview when levels exist. History remains opt-in. | Live quote, fixture long identifier and large price, legacy tick values |
| Market Watch | Moved search to the table and kept identifiers and headings visible during scrolling. Numeric columns align. | Live ten-instrument catalog, component filtering and sort tests |
| Instrument Workstation | Added in-place symbol selection, retained the ticket, executions, catalog and book. | Switched instruments and restored the original selection in Chrome |
| Charts | Sized the canvas for standalone use, compacted history failure, added fit and last-30 ranges. | Live 501 fallback, 40-bar browser fixture, keyboard-accessible data table |
| Order Book | Shows best prices when the gateway supplies quotes without levels. The legacy ladder retains per-side volume scaled against a common maximum. | Live top of book and legacy depth fixture |
| Paper Trading | v1 shows the ledger beside the ticket. Legacy exposes seed/reset. The form checks session eligibility on submit. | Browser checked both modes and offline submission gating. Reset and seed were not invoked on the gateway |
| Orders | Symbol selector, pinned order IDs and aligned quantity/sequence columns. Existing cancel confirmation and queue filter remain available. | Empty live queue and component fixtures for filtering/cancellation |
| Executions | Added local instrument selection, pinned trade IDs and numerical alignment. Side filter, model, units and event timestamps remain visible. | Live paper fills and width sweep |
| Portfolio & Risk | Consolidated ledger metrics, emphasized a latched kill switch, ordered rejections newest first and aligned positions. | Live ledger and rejection list, component risk-state checks. No live kill command issued |
| Strategy Lab | Identifies strategies by server ID, retries an unavailable catalog and refreshes lifecycle state after an accepted command. | Live 501 and fixture resume using encoded ID |
| Backtesting | Keeps submitted strategy version, dataset ID and hash with queued runs across workspace navigation. | Fixture queue and results navigation. Live dataset and strategy catalogs unavailable |
| Market Replay | Grouped playback, rate and sequence controls and separated command errors from routine status. | Fixture play, speed and seek payloads, legacy gating in Chrome |
| Analytics | Replaced blank metric-reference rows with the 18 engine definitions. Lookup keeps server status, raw units and missing-value reasons. | Fixture run metrics and all 18 definitions checked in Chrome |
| Benchmarks | Retains the last successful configuration and measurements while editing or retrying. Within-workload bars complement exact throughput and percentile values. | Live 37-order balanced workload, three implementations, unit test for retained count |
| Data Sources | Shows instrument-level source, quality and event/receive clocks even when adapter inventory is unavailable. | Live inventory 501 alongside actual quote diagnostics |
| System Monitor | Shares the buffer capacity with the store, groups metrics and aligns stage latencies. | Live REST-only mode, fixtures for streamed metrics and reconciliation |
| Settings | Shows the actual workstation origin alongside the default gateway bind. | Local origin rendered on the runtime page |

## Verification and measurements

| Status | Check | Result |
| --- | --- | --- |
| PASSED | `npm.cmd run typecheck` from frontend | TypeScript project build |
| PASSED | `npm.cmd test -- --reporter=dot` from frontend | 31 tests across three suites |
| PASSED | `npm.cmd run build` from frontend | Production bundle, legacy CSS and local favicon generated |
| PASSED | `node frontend/scripts/workspace-smoke.mjs http://127.0.0.1:18176 19278 "$env:TEMP/basalt-monolith/final" --integration` from repository root | 17 routes × 1920, 1440, 1280, 1024, 768, 390 and 320px. Usable viewport excludes the scrollbar. Zero uncaught exceptions. Zero console API warnings/errors during the layout sweep |
| PASSED | Keyboard and motion | Tab then Enter reaches main content. Tests cover navigation focus and invalid inputs. Browser checked representative contrast pairs and reduced-motion button transitions |
| BLOCKED | Live positive strategy, dataset, history and provider workflows | Gateway returned HTTP 501. Production fallbacks inspected. Positive chart and research cases used fixtures where listed |
| BLOCKED | Live WebSocket delivery | Gateway advertises REST-only operation. Store tests cover streams, sequence gaps and snapshot reconciliation |
| NOT RUN | Standalone frontend lint | No lint script in frontend/package.json |
| NOT RUN | Screen reader session, cross-engine browser sweep, production-scale performance soak, native engine suite | Verification used desktop Chromium with emulated viewports and the local gateway |

Entry JavaScript grew from 92.87 to 94.79 kB gzip, stylesheet from 7.20 to 8.01 kB. The deferred chart library stayed at 53.09 kB gzip. On the final run, route dispatch to observed heading measured 7 ms median and 9 ms p95 including debugger round trips. These are local navigation timings. The test did not measure sustained frame time or field performance.

Local evidence is in `%TEMP%/basalt-monolith`. Compare `baseline/1440-Overview.png` with `final/1440-Overview.png`. The directions folder holds the three design trials. The final folder contains all 17 desktop routes, three phone workspaces and a 320px populated chart. Screenshot artifacts are local and may expire with temporary-file cleanup.

## Completion gates

| Gate | Assessment |
| --- | --- |
| A · Direction | PASSED. Three compositions compared, selected shell and workspace layouts reviewed in Chrome. |
| B · Foundations | PASSED. Shared page headers, metrics, empty states, local palette and native form controls. |
| C · Coverage | PASSED. All 17 destinations inspected. See workspace evidence above. |
| D · Functional preservation | PASSED for tested frontend paths. Live positive cases requiring unavailable services remain BLOCKED. |
| E · Data honesty | PASSED for observed data and fixtures, including null quotes, retained snapshots and unavailable history. |
| F · Accessibility | PASSED for listed automated checks. Manual assistive-technology testing NOT RUN. |
| G · Responsive quality | PASSED at all seven widths, including Windows scrollbar space and a populated narrow chart. |
| H · Performance | PASSED for measured bundle and local navigation checks. Long-session profiling NOT RUN. |
| I · Security | Reviewed frontend scope. Existing simulation, confirmation, encoded ID and request-ID boundaries remain in use. No backend, credential storage, dependencies or deployment changes. |
| J · Automation | PASSED for typecheck, tests and build. Lint unavailable. |
| K · Browser | PASSED for local Chromium, including recovery and the evidence limitations above. |
| L · Git integrity | PASSED. Changes committed locally on main, unrelated paths preserved, no push. |

## Commit history

The 50 proposed units included work present at baseline. Related changes with the same verification path share a commit. Seventeen implementation, discovery and verification commits precede the final documentation checkpoint. The previous 40 are excluded from this count.

```text
b72f882 test(ui): baseline all workspaces and compare three workstation compositions
af0bc96 ui(shell): compact navigation and expose the local simulation context
0abc3ee ui(foundations): share semantic metric bands and compact workspace states
5cdd440 ui(market): keep watchlist filters headers and instrument IDs with their quotes
f45fc6d ui(instruments): switch the active symbol within trading workspaces
cc8cf5a ui(charts): size price history by workspace and restore the measured range
88ca1d8 ui(sessions): prioritize the active paper ledger and group replay commands
24439dd ui(diagnostics): surface retained snapshots, quote provenance and latched risk
433ea53 ui(benchmarks): retain completed measurements with their submitted configuration
00c34ee fix(quotes): preserve withdrawn prices and read overview spreads from the quote stream
5792687 ui(trading): distinguish quoted prices from depth and pin blotter identifiers
1c3a804 ui(research): retain submitted dataset and strategy identities with queued runs
b7cd38f test(ui): check usable viewport width, chart range controls and session recovery
c593bcb ui(analytics): explain ledger metrics independently of measured run results
70fae9e ui(runtime): report the active origin and enforce session state on paper submission
1da13dc test(workstation): cover symbol switching, research definitions and reduced motion
fab0a80 ui(benchmarks): compare measured throughput on a shared per-workload scale
```

The final checkpoint is titled `docs(ui): record Monolith evidence, milestone coverage and release limits`. To include its hash, run `git log --reverse --oneline 814400b..HEAD` on this checkout.
