# Economy migration proposal — preliminary

These are proposals inferred from inspected source, not existing functionality. Further audit and invariant testing are prerequisites for design commitment.

1. Preserve and characterize current REST/MCP, synthetic paper runner and legacy behavior with integration tests. Define environment and price provenance in contracts before routing new state.
2. Build a small isolated world aggregate with one integer currency, two participants, one fictional instrument and explicit genesis issuance. Give it a single ordered simulation clock and deterministic command/event sequence.
3. Adapt `MultiInstrumentEngine` behind a world-owned command boundary. Reserve buyer cash and seller inventory before matching, atomically settle both sides and fees, release reservations on cancel/fill, and reject any transition that violates cash or asset conservation. The engine currently exposes matching, not this settlement guarantee.
4. Derive quote/depth/trade observations and time-bucketed candles from committed internal executions. Make observation provenance explicit; keep real-market data and its pricing separate.
5. Introduce a deterministic participant scheduler with two simple strategies that submit real orders through the same risk and settlement boundary. Reuse strategy interfaces where they fit; do not confuse the existing synthetic quote generator with a market participant.
6. Persist a versioned genesis, accepted commands/events and coherent snapshots including book, accounts, clock, scheduler and random state. Test crash boundaries and restore equality, not just serialization of individual subsystems.
7. Expose environment/session identifiers end to end and adapt the workstation. Preserve research and real-market workflows as separate operating modes; only share UI/read-model pieces whose units and provenance are explicit.

The matching core, fixed-width types, instrument catalog, risk checks, strategy interfaces, bounded event bus, persistence primitives and chart components may be reusable after testing; none is asserted reusable unchanged without integration review. Corporate production, banking, monetary policy, blockchains, DEXs and distributed execution should wait until local ownership, conservation and deterministic event boundaries are proven. Their eventual integration benefits from stable participant, asset, command and settlement boundaries, but no framework for them is required now.
