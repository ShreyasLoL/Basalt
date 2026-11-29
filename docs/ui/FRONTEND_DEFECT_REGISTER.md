# Monolith frontend defects

Baseline `814400b`. Open the named workspace at 1440 × 900 unless another viewport is specified. Severity P1 indicates misleading data or major functional loss. P2 indicates significant usability or accessibility impact. P3 indicates visual refinement.

| ID | Workspace | Severity | Reproduction and cause | Resolution to verify |
| --- | --- | --- | --- | --- |
| M01 | Shell | P2 | At laptop height the 17 destinations compete with a tall brand block and two separate status areas. Breadcrumb repeats the heading. | Compact navigation and a contextual service bar |
| M02 | Overview, monitor, portfolio | P2 | Compare adjacent metric tiles. Each has a separate border and repeated detail. | Shared metric band and aligned comparison columns |
| M03 | Market Watch | P2 | Find the filter while reading the watchlist. It sits in the global bar and the workspace title appears twice. Scroll sideways to compare numerical columns. | Local table tools, stable identifiers and numerical alignment |
| M04 | Charts | P2 | Open Charts on a wide monitor. Its 270px canvas uses the same height as the embedded panel. An unsupported history route leaves a large vacant graph. | Workspace-sized canvas with explicit loading and fallback |
| M05 | Research, orders, system | P3 | Open an empty panel. A decorative dash and 160px minimum height separate the explanation from nearby controls. | Compact shared empty state |
| M06 | Replay | P2 | At desktop width inspect speed, play and seek. The speed selector shares the transport row and routine guidance uses warning styling. | Group transport, speed and seek with distinct command feedback |
| M07 | All routes | P3 | Open production entry and inspect Network. Browser requests a missing favicon. | Provide a local brand mark |
| M08 | Instrument context | P2 | Open a selected-instrument workspace. The page subtitle shows the numeric ID without the symbol. | Show catalog symbol and identifier together |
| M09 | Paper Trading | P2 | Open Paper Trading on REST v1. Legacy seed/reset controls occupy a full column while disabled. | Prioritize account information on v1 and retain legacy controls on legacy sessions |
| M10 | Overview | P1 | Disconnect after a snapshot. The quote can remain available while the selected-instrument service is disconnected. | Label retained quote values and suppress unsupported current-state claims |

## Design exploration

Local QA screenshots are under `%TEMP%/basalt-monolith`. The baseline directory contains every desktop destination and representative phone captures. The directions directory contains three isolated renderings. Industrial grouped related metrics within a single band. Exchange compacted the watchlist and left more rows visible. Research gave run configuration and results independent surfaces. Use the industrial shell, exchange table density and research split where each fits its task. Keep native controls, local fonts, restrained motion and existing commands.

Baseline checks passed at 1920, 1440, 1280, 1024, 768, 390 and 320 CSS pixels. Initial JavaScript was 92.87 kB gzip, CSS 7.20 kB and the deferred chart chunk 53.09 kB. Chrome reported zero console API warnings/errors and no uncaught exception. The gateway returned 501 for strategy, dataset, history and provider resources. The favicon returned 404.

## Resolution and verification

| Defect | Outcome | Verification |
| --- | --- | --- |
| M01, M07 | Fixed in `af0bc96` | All routes opened at seven widths. Missing favicon response disappeared. |
| M02, M05 | Fixed in `0abc3ee` | Desktop and phone screenshots, semantic metric lists and empty-state tests. |
| M03 | Fixed in `5cdd440` and `f45fc6d` | Live catalog, local filter and narrow scroll region. |
| M04 | Fixed in `cc8cf5a` and `88ca1d8` | Live fallback and populated 40-bar fixture. |
| M06, M09 | Fixed in `88ca1d8` | Live v1 ledger, legacy reset availability, offline gating and replay command tests. |
| M08 | Fixed in `f45fc6d` | Two live instrument selections checked against ticket and catalog. |
| M10 | Fixed in `24439dd` and `00c34ee` | Offline retained-snapshot banner and null bid regression. |
| M11 · P2 · responsive | Fixed in `b7cd38f` | 320px body minimum exceeded the usable width with a vertical scrollbar. Final screenshot and clientWidth assertions confirm the repair. |

Remaining integration limits are documented in [the verification report](MONOLITH_REPORT.md).
