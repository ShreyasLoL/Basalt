# 13. Rebuild the evidence yourself

A repeatable result needs more than a screenshot. Keep the plan, exact implementation, inputs, observations, failures and the rules used to calculate the final number. Your central question is simple. If you run the same experiment tomorrow, can you tell which part changed?

## A small laboratory exercise

Use the [setup instructions](../axiom/RESEARCH.md). Choose a new directory. This example uses an existing Windows Release build.

```powershell
$w = 'build-genesis-verify/basalt_axiom.exe'
python -B -m scripts.axiom.run experiments/axiom/check.json out/lesson --worker $w --jobs 2
python -B -m scripts.axiom.analyze out/lesson out/lesson.json --select 1
$r = Get-Content -Raw out/lesson.json | ConvertFrom-Json
$r.runs | Select-Object index,case,seed,status,state | Format-List
```

Rows 1, 3 and 5 use seed 42. Compare the long hexadecimal state strings. Each string is a digest, a compact fingerprint of the native terminal state. The first run executes uninterrupted. The second serializes at step 61, reads that image back and continues. The third records less often. Their state digests should match. Row 7 withdraws liquidity providers and should differ. The experiment can take a different amount of time each day without changing a simulated outcome.

Open `out/lesson.json` in Economic Research. The same object contains summary statistics across seeds and detailed observations for one selected run. Try the diagnostics selector. Two seeds do not justify a bootstrap interval. Repeat the analysis with `--select 7` and a new filename. The comparison should change what you inspect while leaving the native study untouched.

## Read one transaction as a systems engineer

```mermaid
sequenceDiagram
 participant T as Trader rule
 participant W as Runtime
 participant E as Staged exchange
 participant A as Audit observer
 W->>T: Available resources and permitted signals
 T-->>W: Decision or no order
 W->>E: Reserve, match, settle both sides
 alt Error
 E-->>W: Discard staged work
 else All actions succeed
 E-->>W: Commit staged state
 W-->>A: Quotes, fills and cancellations
 end
```

Find `step_impl` in [runtime.hpp](../../include/basalt/economy/runtime.hpp). A cycle can contain many orders. If the final action fails, publishing only the earlier changes would make a half-committed step. A staged object lets the runtime work on a candidate and swap it into place on success. The observer sees committed activity. A C++ pointer to an optional trace allows the normal path to run without collecting research data. The observer never chooses execution prices.

Follow the [worker loop](../../src/axiom/main.cpp). It owns the runtime using `std::unique_ptr`. Ownership is explicit, and leaving scope releases it. A checkpoint is a structured description of state, not a copy of memory addresses. The restored world reconstructs the exchange and validates it. The program checks the encoded state before continuing. A malformed image must fail even if its final cash total looks reasonable.

There are two kinds of recovery. A Sandbox checkpoint preserves a user's operating world. A research collection remembers which independent trials finished. If a worker dies, the coordinator can rerun that one job. Publishing `run.json` last prevents a half-written trace from appearing complete. Repeat the first command above. Verified runs should be reused. For a safe automated interruption example read [the disposable-directory test](../../tests/axiom_process.py).

## Why can a million steps be easier than two?

Suppose a class of 25 students looks up occasionally to trade, while 9,987 students all need desks, paper and initial allocations before the first trade. Counting the bell rings ignores almost all the work. The sparse million-step trial took about 3.38 seconds wall time and accepted 6,544 orders. Initializing and running the two-step 9,987-trader trial, including restore, took about 8.86 seconds on the test machine. At ordinary cadence the 96-trader capacity probe stopped at step 20,108. A claim about speed needs the workload and the stopping condition.

One improvement was surprisingly small. In C++, indexing a mutable `std::map` with a missing key inserts a default value. A check that merely wants to know whether a reservation exists can therefore allocate thousands of empty entries. In [world.cpp](../../src/economy/world.cpp) look for `find` in the invariant checks. A failed search can mean zero without creating a new entry. The before and after state digests agree on nine workloads. Matching digests are a useful regression check. They cannot show that the original rules were economically good.

**Exercise.** Use [the resources table](../axiom/reference/resources.csv) to compare step throughput with wall time for the largest population. Explain why the ratio of 22,039 to 2,968 milliseconds differs from the ratio of 30,043 to 8,859 milliseconds. Identify one operation that the narrow timer excludes. Then explain why dividing 1,000,000 by 3.38 does not estimate orders per second.

## Explaining your work in a conversation

* For a general audience, draw the three cash boxes. Explain how the household can run low even while every coin still exists.
* For a software engineer, follow one order through reservation, execution and cancellation. Show the test for a failed or restored cycle.
* For a systems engineer, distinguish virtual time from wall time, explain staged publication, then defend one measured optimization with its control.
* For a financially knowledgeable reader, define the price reference and the missing observations. Explain why a liquid-looking quote can coexist with insolvency.
* For a researcher, state the prediction, intervention, control, held-out result and one reason you declined to change the default. Explain which code you have examined yourself and which evidence you have independently reproduced.

[Research guide](../axiom/RESEARCH.md) · [Decision and limitations](../axiom/VALIDATION.md) · [Return to the handbook](00-START-HERE.md)
