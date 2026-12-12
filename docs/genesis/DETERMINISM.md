# Sandbox determinism

## Reproducible inputs

A Sandbox run depends on the versioned genesis configuration, its seed, and the ordered sequence of accepted commands. Genesis includes instrument definitions, allocations, participant schedules, model version, fees, and events. Keep the same normalized genesis and command order when comparing runs. A manually placed order can change later participant observations even when both runs have the same seed and reach the same virtual time.

The runtime serializes transitions. A successful step advances virtual time by one second. Order submission and cancellation can advance the revision while leaving the clock at its current second. Participant scheduling and event activation use virtual step numbers. The pacing worker determines when to request a step in wall-clock time, so two live sessions can finish with different command sequences. [World runtime](../../include/basalt/economy/runtime.hpp) · [Pacing worker](../../src/economy/paced_world.cpp)

## Inside a step

Genesis validation sorts configured participants by ID. The scheduler visits those due at the current step in that order. It replaces eligible autonomous orders and observes the resulting book before each decision. A later participant on the same step can therefore see the effects of earlier decisions. Random choices are derived from stable inputs such as seed, participant ID and step. Event jitter includes the event ID. Matching respects price and resting order sequence. [Genesis validation](../../src/economy/world.cpp) · [Participant rules](../../include/basalt/economy/participant_strategy.hpp) · [Matching](../../src/core/multi_instrument_engine.cpp)

## Recovery evidence

`WorldRuntime::replay` starts from genesis or a validated base image, then applies the journal in order. It requires one committed revision per logged command and rejects invalid run lengths. Image recovery validates the exchange and reconstructs runtime state before it can accept another command. Existing participant model versions preserve their recorded scheduling and decision semantics. [Journal codec](../../src/economy/checkpoint.cpp) · [Exchange restoration](../../src/economy/exchange_world.cpp)

The `Presets/EconomyScenarioStress` cases run 1,000 steps in each of the five default scenarios, using seeds 0, 42, and the maximum unsigned 64-bit value across the cases. They check ledger and exchange invariants every 100 steps. At step 1,000, they compare the canonical serialized state of the original world and journal replay, including clock, accounts, reservations, engine state, accepted receipts, executions, bars, and market totals. They decode an image and advance the original, replayed, and image-restored worlds ten more steps. The final comparison covers the same serialized state and checks integrity in all three worlds. [Scenario stress tests](../../tests/test_economy.cpp)

```powershell
cmake --build build-genesis --target basalt_economy_tests
ctest --test-dir build-genesis -R EconomyScenarioStress --output-on-failure
```

The tests also compare the revision-1,000 image against a fixed SHA-256 digest for each preset and seed pair. Clang 22.1.8 and MSVC 19.51 Windows x64 Release builds matched all five digests and passed continuation checks. This establishes agreement across those compilers on Windows for the tested inputs. The Linux CI jobs run the same assertions when the commit reaches CI. Cross-OS and cross-version reproducibility remain unverified. The separate lifetime-ceiling test covers recovery of 100,000 receipts and a final settled trade.
