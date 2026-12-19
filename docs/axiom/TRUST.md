# Architecture, reproducibility and trust boundaries

## One writer for each world

```mermaid
flowchart LR
 P[Integer plan] --> C[Python coordinator]
 C -->|canonical Genesis on stdin| N[Native worker]
 N --> R[WorldRuntime]
 R --> M[MultiInstrumentEngine]
 R --> L[Reservations and bilateral ledger]
 R --> O[Operating closes]
 R -->|committed observations| N
 N -->|bounded JSON lines| A[Private attempt directory]
 A --> V[Integrity checks and analysis]
 V -->|snapshot file| U[Laboratory]
 U -->|download plan| P
```

The [worker](../../src/axiom/main.cpp) calls the existing runtime. Its staged step can close firms, replace autonomous quotes and settle bilateral fills. Trace records include the immediately preceding best prices and submitted results. A failed staged cycle cannot publish a successful trace. A write failure after a committed step fails the experiment. The original world is private to that process. The independent [circulation checks](../../include/basalt/economy/circulation.hpp) run at every close. The operator supplies a trusted executable by path. No browser or MCP operation selects that path. The browser has no reference back into this worker's memory.

## Randomness contract

| Path | Inputs and scope |
| --- | --- |
| [Operating conditions](../../include/basalt/economy/conditions.hpp) | Unsigned seed plus block-dependent 64-bit integer mix. A six-close block has an event starting on its second or third close, lasting two or three closes. Type cycles with block and seed mod 3. Demand halves, input capacity falls to a quarter or selected demand and capacity expand by half. Steady bypasses this. |
| [Participant decisions](../../include/basalt/economy/participant_strategy.hpp) | Noise combines seed, step and participant ID by xor then unsigned mixing. Takers use a separate salt. Decisions do not advance a shared generator. Style, phase and mandate assignment are deterministic functions of index. Signals change decisions through observable outcomes. |
| [Legacy schedules](../../include/basalt/economy/runtime.hpp) | Earlier scenario jitter and older autonomous price paths retain their version-specific inputs. Operating worlds exclude that event list. Receipt sharding in exchange_world is deterministic indexing. |
| Bench and server | workload_generator uses seeded mt19937_64 and library distributions. The legacy server has a separate simulation RNG. Server entropy, browser request UUIDs, transfer IDs and temporary filenames serve operational purposes. None feeds the headless world. Never substitute predictable simulation seeds for those identifiers. |
| Inference | Python's local bootstrap generator starts from 181 for each paired metric. Command order and native worker completion order do not feed resampling. |

Separate functions prevent observation from consuming future draws. They do not prove independent stochastic samples. XOR inputs can coincide under changes to seed and ID. Modulo mappings, shared timing and deterministic category rotation create dependence. Preserving the original streams enables matched interventions. A participant sees different quotes if another acts earlier. Comparing populations can therefore change much more than one random draw.

The runtime uses ordered IDs, integer balances, checked settlement and virtual steps. Within a run there is no concurrent participant scheduler. The Python pool runs up to four independent processes and records results by expanded job index. Timing, memory, gzip content, toolchain metadata and source hash can differ. Compare the native terminal state SHA-256 and corresponding metrics, allowing for statistical roundoff. The state includes configuration. A neutral v8 trial and v7 control can have identical economics and different image digests. Same config with changed sampling or restore step should retain the digest. Cross-OS identity remains unverified.

## Publication and recovery

* Schema 1 plan and collection use canonical sorted, compact JSON. The collection includes the plan, count and executable SHA-256. Run identity hashes that object, zero-based index and expanded job. Each numbered slot holds one attempt at an index. The raw files are `collection.json` and, for example, `0001/0/genesis.json`, `trace.gz` and `run.json`.
* A successful run includes source revision at launch, tracked dirty bit, Python version, build string, native Genesis digest, artifact hashes, state digest, sizes and timings. The source revision describes the coordinator checkout. A cached executable can predate that checkout. Compare worker hashes and record how it was built. Analyzer snapshots also fingerprint Python module bytes. These are consistency checks, not signatures or proof against an operator who can rewrite all files.
* The worker emits schema 1 start, ordered cycle, close and sample records as applicable, then an end or failure. The coordinator checks cadence, counts, native configuration and completion. The analyzer verifies digests, recomputes identities and reconstructs accounts, statements and trade sides. Unknown or incomplete rows cannot produce a valid complete analysis. The operator should inspect errors before reusing a collection. Snapshots are derived and may be regenerated.
* A new attempt directory is claimed exclusively. The compressed trace is flushed and synchronized before the completion marker. JSON uses a synchronized temporary file in the containing directory and a no-replacement rename on Windows or an exclusive hard link followed by unlink on POSIX. Publication requires suitable local filesystem semantics. No directory fsync or power-loss durability guarantee is made. A crash between link and unlink can leave a multiply linked marker. Verification rejects it. Keep the original, use a new collection and compare state digests. Use one coordinator per root. An in-flight attempt is indistinguishable from an interrupted attempt to another reader.
* Missing job folder means pending. An attempt without a marker is interrupted. Resume the same plan and binary after confirming the prior coordinator has stopped. Completed attempts are checked and reused. Interrupted attempts get a fresh number. Recorded failures persist unless `--retry` is supplied. A cap of 32 attempts, missing intermediate slot, duplicate completion, changed job, unknown schema or digest mismatch stops reuse. Preserve damaged directories for diagnosis. Do not edit the marker to mark a run successful.
* Restart testing uses an in-memory native runtime image after the specified step, checks round-trip identity, and continues. Every full command window can compact to an image. An interrupted research worker reruns from the beginning of that job. These files are separate from the Sandbox journal and private storage. Genesis 1–7 still use existing contracts. Genesis 8 requires model 12 and the trial policy. Rebuild with compatible code for old images, never relabel versions. Early development snapshots lacking the plan must be regenerated using the current analyzer. No automatic downgrade.

## Security review

Use a trusted local operator, trusted parent paths and an operator-owned folder outside shared or served directories. File and directory checks reject linked leaf files, nonregular files, oversized artifacts and redirected attempt roots. Python 3.12+ provides junction detection. These checks cannot defend against a hostile concurrent filesystem owner, malicious executable or every ancestor redirection. The local CLI is not a hostile archive sandbox. It does not extract paths from gzip or a user-supplied case name. Arguments are passed as an array without shell evaluation. No automatic retries of published failures. The remaining time and space limits are [explicit](PERFORMANCE.md).

Native Genesis parsing checks duplicate fields, unknown fields, depth, integer domains, issuance and ownership. Multipliers are bounded before arithmetic. Even expanded 30,000 units at 10,000 and a four-million fixed bill across up to 120 missed periods fit signed 64-bit given native policy limits. Costs use checked cash transfers and bounded whole-unit operations. Analysis uses Python integers for amounts until ratios or averages are required. Report rendering uses approximate JS numbers for displayed statistics and string tokens for seeds. Treat external snapshot content as untrusted. The reader limits file size, row counts, field types and numeric ranges, uses text rendering and fixed download names, and never inserts plan text into shell commands. It cannot certify embedded claims. Verify original collections in a trusted environment.

HTTP and MCP gained no experiment execution, file upload or privileged trading routes. Existing operator paths accepting Genesis still rely on native validation and existing server request controls. Exercise original request guards, storage ACLs and registry tests with the full suite. No worker consumes live data, API keys, browser cookies or operator checkpoints. Development dependency review identified [the Vite advisory](https://github.com/vitejs/vite/security/advisories/GHSA-p4f5-76q4-ffq7). Updated to 7.3.8 and observed zero npm audit findings. The local pattern scan and targeted static analysis in [release checks](RELEASE.md) have limited coverage. They do not constitute a penetration test.
