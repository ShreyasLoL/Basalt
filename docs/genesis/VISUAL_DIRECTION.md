# Genesis visual direction

BASALT uses warm graphite as its canvas, raised stone tones for the active surface, copper for selection, and champagne gold for focus. Sage and oxide identify signed values where text carries the same meaning. The workstation uses a display face for page titles and lead figures. Tables and clocks use tabular numbers. [Workstation styles](../../frontend/src/styles.css)

## Three compositions

| Composition | What leads | What the browser run showed |
|---|---|---|
| Industrial economic observatory | A large broad-index level beside market breadth. Sector capitalization, market watch, scenario events, history, and issued supply provide the next levels of detail. | The sector-shock world at revision 388 showed a broad index of 9,982 against a 10,000 base. All twelve constituents were priced. Breadth showed five rising, five falling, and two unchanged. |
| Professional exchange workstation | The selected instrument's price history and order book share the first desktop row. The ticket, receipts and executions follow the current market. | Selecting SLATE in Market Watch opened its exchange view and focused the workspace. A resting two-unit bid reserved two minor units of cash and cancellation released them. The chart used actual committed executions. |
| Modular scientific research environment | Experiment inputs stay together. A completed result gets its own panel with the test outcome, equity trace, and dataset and manifest verification. | A SLATE run at revision 442 used seven finalized bars and three test bars. It recorded zero simulated executions and showed the flat equity trace. Returning to Sandbox showed revision 442 again. |

The three arrangements share the same shell and palette. The observatory gives aggregate values the most space, the exchange gives chart and book immediate visual priority, and the Laboratory pairs experimental controls with the output they produced. Ownership has a separate ledger view with account inspection and world integrity checks. The active world, market selection and pending order draft are shared within the Sandbox views. [Application shell](../../frontend/src/App.tsx) · [Sandbox workspaces](../../frontend/src/Sandbox.tsx) · [Research result](../../frontend/src/SandboxResearch.tsx)

## Rendered checks

Captured real Chromium browser views of the observatory, exchange and completed Laboratory run at 1440 CSS pixels. Checked the Laboratory after a real run at widths of 1920, 1440, 1280, 1024, 768, and 390 pixels. The two panels stacked below their desktop breakpoint, with no document-level horizontal overflow at those widths. At 390 pixels the mobile workspace selector opened Ownership, and keyboard focus reached the Laboratory result download with a visible outline. Browser logs showed zero warnings or errors in the final verification session.

Measured contrast for selected color pairs from the stylesheet using sRGB relative luminance. Index text against the raised panel was 12.03:1. Muted text against the base and raised panels was 7.54:1 and 6.71:1 respectively. Gold focus against the raised panel and form field was 7.33:1 and 8.43:1. These measurements cover the named color pairs.
