import { checkpointFixture } from "./test/checkpoint";
import { describe, expect, it } from "vitest";
import { readFile } from "./files";
import { buildPlan, preset } from "./plan";

describe("local Chronos files", () => {
  it("round-trips a native request with quoted nanoseconds", () => {
    const plan = buildPlan(preset("operating"));
    expect(readFile(JSON.stringify(plan))).toEqual({ plan });
  });
  it("keeps the checkpoint intact for native checksum verification", () => {
    const checkpoint = checkpointFixture({ config: buildPlan(preset("race")).config });
    expect(readFile(JSON.stringify(checkpoint))).toEqual({ checkpoint });
  });
  it("rejects duplicate keys, coercions, deep input and reports masquerading as requests", () => {
    for (const text of [
      '{"schema":1,"until_ns":"1","config":{}}',
      '{"schema":1,"until_ns":"003","config":{"version":1}}',
      '{"schema":1,"until_ns":"9223372036854775808","config":{"version":1}}',
      '{"schema":1,"until_ns":"1","config":{"version":1,"version":1}}',
      '{"schema":1,"until_ns":"1","config":{"version":1,"versi\\u006fn":1}}',
      '{"schema":1,"until_ns":"1","config":{"version":1,"tie_seed":9007199254740993}}',
      '{"schema":1,"until_ns":"1","config":{"version":1.0}}',
      '{"schema":1,"until_ns":"1","config":{},"resume":{}}',
      '{"schema":1,"summary":{},"checkpoint":{}}', "[".repeat(25), " ".repeat(65537),
      '{"schema":1,"config":[],"sha256":"' + "a".repeat(64) + '","time_ns":"0"}',
      '{"schema":1,"until_ns":"1","config":{"version":1,"bad":"\\x"}}',
    ]) expect(() => readFile(text)).toThrow("Choose an original Chronos 1 plan or checkpoint");
  });
});
