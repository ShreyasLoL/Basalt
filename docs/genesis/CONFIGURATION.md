# Sandbox genesis configuration

Generate an editable versioned JSON configuration with `basalt_server --print-sandbox-genesis`. Redirect stdout to a file, edit it, then start with `basalt_server --sandbox-genesis PATH --sandbox-checkpoint PRIVATE_PATH`. Use `--sandbox-volatile` in place of a checkpoint for a disposable world. The workstation discovers the active world; for workstation access, use a world ID containing only ASCII letters, digits, hyphens, and underscores.

The document uses the same versioned genesis representation as checkpoints. Currency issuance is in minor units; primary allocations are `[participant_id, cash_minor, asset_quantity]`. Secondary instruments list allocations as `[participant_id, quantity]`. Issued currency and assets must exactly equal their respective allocations. Each participant is `[participant_id, interval_steps, phase, reference_ticks, inventory_limit, strategy, instrument_id]`; instrument ID may be omitted for the primary market. Strategy codes are 0 noise, 1 value, 2 market maker, 3 momentum, 4 mean reversion, and 5 liquidity taker. Company, index and event definitions can be edited in the printed configuration using their existing array shapes.

The parser rejects malformed JSON, duplicate keys, unknown object fields, nesting beyond 64 levels, documents larger than 4 MiB, and genesis configurations that fail world validation. `--sandbox-genesis` cannot be combined with `--sandbox-scenario` or `--sandbox-seed`; specify those values in the file. Warm-up remains a separate startup option.

An existing checkpoint is never reset or migrated to match the file. Startup compares the normalized complete genesis and refuses a mismatch. Use a new private checkpoint path or volatile mode for a different configuration. Explicit checkpoint directories remain operator-trusted and should be private.

The Sandbox workspace also offers **Download initial genesis configuration**, backed by `GET /api/v1/sandbox/worlds/{id}/genesis.json`. This exports immutable starting conditions, not current account balances or a checkpoint.

The download response includes `X-Basalt-Genesis-SHA256`, the SHA-256 of its exact canonical JSON response bytes. It identifies immutable initial conditions and remains unchanged as the world trades or restarts.
