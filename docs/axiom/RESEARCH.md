# Run an Axiom study

A study asks what changes when you intervene in an operating world. Each run starts independently. The worker never attaches to your open Sandbox. Use Python 3.11+ with the standard library, Git and the native build described in the [root guide](../../README.md). Use a private local directory. All commands here start at the repository root. On Windows, this example uses an existing single-configuration Release build. A Visual Studio multi-configuration build puts the executable under Release.

```powershell
cmake --build build-genesis-verify --target basalt_axiom --parallel 3
$worker = 'build-genesis-verify/basalt_axiom.exe'
python -B -m scripts.axiom.run experiments/axiom/check.json out/my-check --worker $worker --jobs 2
python -B -m scripts.axiom.analyze out/my-check out/my-check.json --select 1
```

The first two seeds repeat with a mid-run restore, a sparser observer and a withdrawal. Compare the state fields of runs 0, 2 and 4. They should match. Run 6 changes the economy. A directory is resumable with the same executable bytes and plan. Each analysis destination must be new. For a live progress sample, analyze into a new filename during execution. Code 3 means some runs are incomplete, including failed, pending, interrupted or invalid results. Inspect the ledger. Code 2 means rejected input or a processing error. Uncaught operating system or process failures can terminate differently. See [recovery](TRUST.md).

## Workstation

Open Research Laboratory → Economic Research or `/?workspace=economic-research` on the local server. Save a paired study of population and bonus, place the downloaded file in the repository root and use the commands shown in the panel. The browser only reads your selected snapshot. No execution or upload endpoint is required. Recent snapshots hold the last four imports while this workspace remains mounted. Save the original plan for replay or export the original snapshot, preserving full seed precision. Closing the workspace clears the in-memory view. Reloading the UI from scratch needs the local server.

Change the comparison selector and inspect counts before reading intervals. Grid point numbers are zero-based within each case. Use the run ledger and `--select INDEX` for an issuer, investor or execution drill-down. To change the earnings and payout proxy use `--multiple 6`. The allowed range is 1–120 operating periods. This only changes retrospective analysis. Tables display rounded values. Monetary fields use minor currency units. A plan with arbitrary case overrides can mix populations, observation intervals or scenarios. Check run settings before interpreting any pair.

## Plan schema 1

```json
{
  "schema": 1,
  "seeds": [0, 42],
  "base": {"steps": 600, "sample": 10},
  "sweep": {"traders": [24, 96]},
  "cases": [{"name":"control"}, {"name":"withdraw","pause_step":200,"pause_steps":180}]
}
```

One to 128 unique unsigned 64-bit seeds, one to 128 named cases and up to 64 values per sweep axis. Use lowercase ASCII names starting with a letter, then letters, digits, underscores or hyphens, up to 40 characters total. Case values override base values. A sweep axis cannot also occur in either. Axis names sort lexically. Enumerate cases in order, then Cartesian points with the last axis changing fastest, then seeds in input order. Reject duplicate grid points and more than 512 runs. Use the exact name `control` to enable paired effects. Plans reject duplicate keys, floating-point numbers and unknown settings.

Alternatively supply a complete canonical `genesis` object as emitted by `basalt_axiom preset steady 96`, including all allocations, mandates and firm rows. Use operating versions 7 or 8, one issuer per instrument, supported scenario name and 12–9,987 traders. Plan seeds replace the embedded seed. Only steps, restart and sample overrides are permitted. Use the native parser and [Genesis documentation](../genesis/CONFIGURATION.md) for monetary, ID and structural constraints. Axiom expects full canonical defaults even where another import path could infer omitted fields.

## Parameter registry

All numeric fields below are integers. A basis point (bp) is 1/10,000. Ranges include both endpoints. Preset details live in [operating_genesis](../../include/basalt/economy/default_genesis.hpp) and [plan expansion](../../scripts/axiom/config.py).

| Setting | Default and range | Meaning, dependencies and expected effect |
| --- | --- | --- |
| scenario | equilibrium or steady, string | Equilibrium draws conditions. Steady suppresses them. |
| traders | 96, 12–9,987 | More participants per instrument, less starting cash and stock each. A separate fee account needs one spare slot. |
| steps | 300, 1–1,000,000 | Virtual steps. Higher horizons expose distress, capacity and retention limits. |
| sample | 30, 1–100,000 | Steps between observations plus terminal sample. Changes coverage and cost. |
| restart | 0, 0–999,999 | Zero disables. Otherwise restore after this step before the end. |
| period_steps | 30, 30–3,600 | Longer periods slow the service economy relative to decisions. |
| quiet | false, boolean | Suppress all decisions by moving cadence beyond the horizon. Excludes trading controls. No market inference. |
| household | 740,000, 0–1,740,000 | Opening demand cash in minor units. Remainder funds traders. |
| maker_weight | 1, 0–100 | Maker relative cash. Zero can prevent bids. At least one eligible recipient required. |
| rich_weight, shares_weight | 1 each, 1–10,000 | First trader's relative cash multiplier after maker weighting, or relative stock weight in every asset. Limits stay fixed. |
| payout | 5,000, 0–10,000 bp | All issuers' dividend budgets. Whole-per-share floor can eliminate payments. |
| fees | 0, 0–1,000 bp | Buyer pays into a separate non-trading account. Reduces spendable funds. |
| styles | preset cycle, list of 1–32 codes 0–7 | Replaces style assignment and its cadence, phase and information defaults. See [ecology](MARKETS.md). |
| cadence, maker_cadence | makers 6, others 12–24, 1–3,600 steps | Override all or makers exclusively. Phase reduced modulo new cadence. Faster replacement can raise cancellations. |
| sync | false, boolean | Set all phases to zero. ID order still matters. |
| reports | style dependent, boolean | Enable or suppress earnings access. Some rules ignore their reference. |
| delay | 0–6 by ID, 0–30 steps | Override feed lag. Processing delay remains 0–3. |
| horizon | 1–5 by ID, 1–5 periods | Trailing profit window and projection horizon. Longer can smooth and magnify. |
| reference | 50, 3–1,000 ticks | Trader anchor only. Issuer opening reference remains fixed. |
| risk | 2,000 + (397 × zero-based index mod 6,500), 0–10,000 bp | Free cash budget per decision and institutional inventory target fraction. |
| rotate | false, boolean | Rotate access to household cash after payroll. One place per period. |
| bonus_bps | 0, 0–10,000 bp | Transfer a fraction of positive operating surplus to workers before payout. |
| start, periods | 0, 0–10,000 each | First affected operating period and duration. Both positive for changed multipliers. Start must be reached. |
| firm | 0, 0–12 | Zero targets all, otherwise one preset ID within an active window. |
| capacity_bps, demand_bps | 10,000 each, 0–20,000 bp | Multiply available capacity or requested units after seeded conditions. Integer floors. |
| overhead_bps | 10,000, 0–40,000 bp | Multiply fixed payroll expense. Raises income when paid and insolvency risk when cash is tight. |
| pause_step, pause_steps | 0, 0–100,000 each | Positive first step and length together. Withdraw maker quotes on that turn and pause. First step must be reached. |

Explicit trial settings from rotate through pause_steps select Genesis 8 and participant model 12 even if neutral. Windows include the start and exclude start plus duration. The end can extend beyond observation. Zero start and duration mean disabled. Non-trial settings alone retain v7. Weighted allocations use integer floors followed by largest fractional remainders with ID tie-breaking. Check [bounds and costs](PERFORMANCE.md) before scaling.
