# Chronos 1 timing and causality

## Clock and versions

A single owner serializes all events for one operating world. Ordinary plans use Genesis 7. A production intervention uses Genesis 8. The world starts at 1 ns. Scheduled events advance it directly. An empty stretch produces no intervening ticks. The reported time is the last committed event time or origin. The requested horizon is inclusive and does not move the clock by itself.

Instant and Delay use distinct checked signed 64-bit integers in [0, 9223372036854775807] ns. Resolution is 1 ns, with a horizon of roughly 292 years. The range fits existing start times and the unsigned trade timestamp after validation. A finer scale would shorten that horizon and require trade conversion. Addition, subtraction and integer scaling reject overflow, negative delays and backwards time. Canonical decimal strings cross the JSON boundary, with no leading zeros except `"0"`. Display uses seconds and nine fractional digits. No floating-point conversion or hardware timer determines priority. Wall time is for dates, steady time for host performance.

The worker request, config, event order, randomness domains, path names, checkpoint and output use Chronos 1. Config version 1 selects these rules together. Inputs with unknown versions fail. Receipt IDs, trade IDs, schedule IDs, per-market quote sequences and world revisions have different meanings. A committed event advances one revision, including a rejected instruction. Its ordinal need not equal its event ID.

Legacy WorldRuntime and Axiom remain fixed-step by default. One historical step is exactly 1,000,000,000 ns. Periods close every 30 legacy seconds and publish two seconds later. The configurable cadence unit only scales participant eligibility. Chronos replaces legacy participant feed and decision step delays with explicit paths. Even zero latency changes ordering, observation timing, random draws and quote replacement. An event run is a new experiment. The worker accepts the steady and equilibrium operating presets, with optional production trials. Existing archives and live Sandbox commands continue using their own schemas.

## Event order

The queue compares the following keys in order.

1. Scheduled virtual time.
2. Causal micro-round at that time.
3. Phase in the table below.
4. Rank within the phase.
5. Unique monotone event ID assigned at scheduling.

| Phase | Effect |
| --- | --- |
| Close | Commit demand, shocks, supplier payments, dividends, distress and financial statements as one operating period. |
| Publish | Release the closing statement and trailing profits for one market. |
| Market | Receive an immutable top-of-book and latest two trade prices. |
| Statement | Receive a previously released financial bulletin. |
| Report | Receive a private account snapshot and applicable order transitions. |
| Acknowledge | Receive the response to a transmission. |
| Wake | Schedule the next eligibility and optionally begin observation. |
| Observe | Capture the current local view and start computation. |
| Decide | Complete the strategy using the captured frame. |
| Send | Begin simulated order or cancellation transport. |
| Arrival | Compete for one of the shared service slots. |
| Service | Start the allocated non-preemptive service interval. |
| Settle | Validate, reserve, match, settle and stage resulting notifications atomically. |

A child at a later timestamp starts at round zero. At its parent's time it stays in the same round if its phase is strictly later. Otherwise it starts the next round. Already scheduled events of the same phase therefore precede a new same-phase child. A zero-delay report generated at settlement cannot reach an earlier observation in that round. A same-time child never outranks its cause. Slot tickets order service and completion markers. At an exact boundary arrivals count any settlement still pending in that round against capacity. Two consecutive slots can touch. Starting a slot has no financial effect.

An event records its creation timestamp, absolute scheduled time, parent ID, phase, payload and associated entity. Roots are created at origin. For a committed event, scheduled time equals execution time. World identity is scoped by the owning simulation and checkpoint config. A schedule seals when dispatch begins. There is no arbitrary removal of accepted history or future sends. A cancellation is another instruction. Superseded snapshots are consumed and counted as stale. A busy wake is skipped and counted.

The heap has logarithmic insertion and removal and constant-time head inspection. Checkpoint inspection copies and sorts pending work. Preparation can throw without changing the authoritative clock, head, sequence, ledger or subscriber state. All new events and any candidate exchange must fit before nonthrowing publication. Capacity or arithmetic errors stop the transition. Domain rejections commit a response. A same-time dispatch counter bounds causal cascades independently of pending depth. No recursive dispatch is allowed.

## Priority and transport

Order and cancellation delays can differ. Jitter can reorder two messages from one participant. No reservation is made at send, arrival or service start. Arrival rank is a deterministic lottery keyed by tie seed, arrival time, actor and actor-local instruction ordinal. The manifest orders external ordinals per actor. Automatic ordinals use a separate range and wake slot. Client price and order ID do not select lottery priority. A 64-bit rank collision falls through to event ID. This is a reproducible experiment policy, with no guarantee of equal outcomes in a finite sample or protection from an adversary with the seed.

One server handles all markets. Start is the later of arrival and the preceding finish. Completion adds the sampled service delay. Waiting is start minus arrival. Excess simultaneous work receives `SERVICE_FULL` with no order or reservation. Service slots are FIFO by ranked arrival. Once admitted for matching at completion, the existing matching engine enforces price and time priority and self-trade rules. The existing receipt establishes the exchange order, cumulative fills and final state. Matching and financial settlement are indivisible. Prices and bars carry execution time.

An early cancel of an unknown order fails and leaves a subsequent submit eligible. The owner may cancel a resting remainder exactly once. Duplicate, foreign and completed cancellations return `NOT_WORKING`. A later partial-fill report describes an earlier revision and cannot reinstate a released reservation. There is no priority-preserving amendment. Autonomous replacement consumes one cancellation cycle then a later decision with a fresh ID. Corporate failure can change valuation. It does not automatically delist or halt the instrument.

### Intervention timing

The engine checks the number of commits immediately before the event in progress. A window is active when `after ≤ commits < after + length`. Every event counts, including messages unrelated to the affected trader. A halted actor cannot submit a new order at settlement. The actor can cancel. Resting orders retain priority and remain available to other eligible incoming orders. A purchase freeze rejects only new bids. Either restriction may affect an instruction sent before the window opened.

Withdrawal and liquidation change the autonomous action at decision time. An already scheduled instruction remains in flight. Service delays are fixed at admission. Quote and report delays are fixed when the corresponding delivery is scheduled. A production trial applies at the operating close, using period numbers rather than event revisions.

A branch preserves the starting world and adds a future window. The full checkpoint identity includes the configuration, so the two identities may differ immediately. Prefix verification instead compares the committed history, clock, exchange, pending queue, actor views and service state. The first difference search compares cumulative event histories.

## Visibility and strategies

Each preset trader subscribes to its mandate instrument. Settlement publishes one shared immutable snapshot per successful order or cancel to that instrument's subscribers. Sequence numbers increase per instrument. A higher sequence replaces the whole view. A jump records skipped positions. An overtaken or duplicate snapshot cannot roll the view backwards. No incremental depth protocol is implied. Public trades are summarized by latest and previous price. Full execution history stays inside the administrative exchange.

An operating close freezes statements and up to five recent profits. Dissemination starts at publication. A mandate can use only its delivered window. Private balances can reveal the trader's own settled dividend before the public statement. No private notice contains another account or identifies an undisclosed issuer outcome. A private report carries the trader's cash, reservation, assigned inventory, outstanding bid quantity and working automatic IDs as of one revision. Changes list cumulative order status as of that revision. An acknowledgement links to a request without revising balances. A newer full balance can supersede an older one. Every automatic instruction still waits for its own report, even if its balance is overtaken.

A participant has one observation or computation and at most two outstanding automatic instructions. Eligibility follows the preset phase and interval. Busy wakes never build a backlog. There is no mid-computation refresh or silent invalidation. A stale decision can reach the exchange and fail. The strategy receives its policy, derived private seed, static instrument rules and frozen data. Its risk budget deducts reservations and respects outstanding bids. It cannot inspect pending sends, other traders, future releases, the calendar or live books. Administrative manifests can deliberately test overspending. The exchange enforces actual ownership. Disabling autonomy leaves commands, corporate activity and reports operational. Dynamic actor removal and untrusted strategy plugins are outside this version.

## Randomness

Genesis seed controls the existing operating conditions. Temporal sampling uses a stateless SplitMix64 finalizer with separate seed inputs for latency, strategy and tie rank. Domains 1 through 9 correspond to the paths in `latency.hpp`. Domain 20 ranks arrivals, 21 identifies order reports by sender and ordinal, 22 identifies distribution reports by period, and 23 derives strategy seeds. Keys also use recipient and the relevant logical ordinal, wake slot, publication period or per-market sequence. No mutable generator state or worker scheduling enters those keys. Changing the actual economic event stream can still change subsequent observations.

Constant paths consume no random sample. Uniform jitter samples an inclusive integer range, rejecting the incomplete residue block before modulo reduction. Empirical tables use the same index sampling with replacement. Repeated entries carry repeated weight. Each draw has a 128-attempt fail-closed guard. Common seeds pair experiments without forcing unrelated actors to consume the same stream.
