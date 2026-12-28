import { expect, it } from "vitest";
import { testReturn, validateImportedHistoryResult, type ImportedHistoryResult } from "./sandboxResearchResult";

const history: ImportedHistoryResult = {
  history_source: "IMPORTED_UNAUTHENTICATED_BUNDLE",
  history_file_sha256: "a".repeat(64),
  dataset_sha256: "b".repeat(64),
  output_sha256: "c".repeat(64),
  world_id: "history-world",
  world_revision: "0",
  instrument_id: "18446744073709551615",
  currency: "BSC",
  world_durable: false,
  storage_uncertain: false,
  bar_count: 5,
  valid: true,
  invalid_reason: "",
  execution_count: 0,
  final_equity_research_units: "10000",
  fast_period: 1,
  slow_period: 2,
  order_quantity: 1,
  slippage_ticks: 0,
  fee_basis_points: 0,
  initial_cash_research_units: "10000",
};

it("preserves full-width history IDs and the zero opening revision", () => {
  expect(() => validateImportedHistoryResult(history)).not.toThrow();
});

it.each([
  { instrument_id: "0" },
  { instrument_id: "18446744073709551616" },
  { world_revision: "01" },
  { storage_uncertain: true },
  { fast_period: 2 },
  { bar_count: 4 },
  { initial_cash_research_units: "10001" },
  { initial_cash_research_units: "10000010000" },
  { fee_basis_points: -1 },
  { slippage_ticks: 1.25 },
])("rejects inconsistent imported settings %j", fields => {
  expect(() => validateImportedHistoryResult({ ...history, ...fields })).toThrow(/cannot be displayed safely/);
});

it("rounds half a basis point symmetrically without losing whole units above 2^53", () => {
  expect(testReturn("20000", "20001")).toEqual({ change: "+1", percent: "+0.01%" });
  expect(testReturn("20000", "19999")).toEqual({ change: "-1", percent: "-0.01%" });
  expect(testReturn("9007199254740992", "9007199254740993")?.change).toBe("+1");
  expect(testReturn("0", "10")).toBeNull();
  expect(testReturn("20000", null)).toBeNull();
});
