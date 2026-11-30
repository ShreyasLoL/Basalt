# Sandbox scenario presets

Select a preset for a new volatile world with `basalt_server --sandbox-volatile --sandbox-scenario NAME`, or supply `--sandbox-checkpoint PATH` to create a durable world in a trusted private directory. If the checkpoint already exists, an explicitly requested preset must match its recorded scenario; it is never reset or overwritten to apply another preset. Omitting the option reopens the recorded world. Presets are initial conditions and cannot yet be changed in the workstation.

All scheduled effects begin on virtual step 40 and last 120 steps. Each virtual step is one second. Market executions determine prices; the presets do not insert trades or overwrite prices.

- `normal`: no scheduled events.
- `positive-sentiment`: adds five ticks to participant reference inputs in every market.
- `sector-shock`: subtracts eight ticks from participant references for Materials companies.
- `liquidity-contraction`: reduces each affected participant's scheduled decisions to one in four; autonomous orders are cancelled on skipped decisions, while manual orders remain.
- `high-volatility`: adds a deterministic, participant-specific reference jitter of up to eight ticks in either direction. This changes inputs and does not guarantee a particular realized volatility.

Reference inputs are clamped to exchange price bounds. Strategies that do not use reference inputs may respond differently or not at all. Event parameters, timing and status are included in the Sandbox snapshot; the scenario and event definitions persist in the checkpoint.

New server-created worlds run 20 simulated warm-up steps by default before they are published. Use `--sandbox-warmup N` to choose 0–200 steps for a new world. Recovery does not run warm-up again. Startup reports the number of applied steps and their elapsed time; a failed warm-up does not publish a checkpoint. With the default 20 steps, scheduled scenario effects beginning at step 40 remain in the future.
