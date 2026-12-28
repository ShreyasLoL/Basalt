import type { Checkpoint } from "../model";

// Match the versioned shape emitted by src/chronos/replay.cpp. The hashes
// are placeholders for transport tests. Native replay checks their contents.
export function checkpointFixture(overrides: Partial<Checkpoint> = {}): Checkpoint {
  return {
    schema: 1, config: { version: 1 }, events: 28, time_ns: "188",
    history_sha256: "1".repeat(64), exchange_sha256: "2".repeat(64),
    queue_sha256: "3".repeat(64), local_sha256: "4".repeat(64),
    busy: 0, tail_ns: "1", sha256: "a".repeat(64),
    ...overrides,
  };
}
