import { cleanup, fireEvent, render, screen, waitFor } from "@testing-library/react";
import { afterEach, expect, it, vi } from "vitest";
import { SandboxResearchLab } from "./SandboxResearchLab";
import { SandboxResearch } from "./SandboxResearch";
import { createHash, webcrypto } from "node:crypto";

afterEach(() => { cleanup(); vi.unstubAllGlobals(); });
it("routes research to an exact full-width instrument ID", async () => {
  const instrument = "18446744073709551615";
  const fetcher = vi.fn(async (_url: RequestInfo | URL, init?: RequestInit) => init?.method === "POST"
    ? Response.json({ message: "No finalized candles" }, { status: 422 })
    : Response.json({ environment: "SANDBOX", world_id: "sandbox-default", currency: "BSC", instruments: [{ instrument_id: instrument, symbol: "ORE" }] }));
  vi.stubGlobal("fetch", fetcher);
  render(<SandboxResearchLab />);
  fireEvent.click(await screen.findByRole("button", { name: "Run Sandbox baseline" }));
  expect(await screen.findByRole("alert")).toHaveTextContent("No finalized candles");
  expect(fetcher.mock.calls[0][0]).toBe("/api/v1/sandbox/active/catalog");
  expect(fetcher.mock.calls.some(([url, init]) => String(url).endsWith(`/markets/${instrument}/research/baseline`) && init?.method === "POST")).toBe(true);
});
function baselineResult(instrument: string | number) {
  return {
    environment: "SANDBOX",
    world_id: "sandbox-default",
    instrument_id: instrument,
    world_revision: 31,
    currency: "BSC",
    seed: "42",
    source: "SYNTHETIC_VIRTUAL_TIME",
    strategy: "SMA_CROSSOVER",
    fast_period: 1,
    slow_period: 2,
    order_quantity: 1,
    price_scale: 10000,
    slippage_ticks: 0,
    fee_basis_points: 0,
    cost_model: "ZERO_FEES_ZERO_SLIPPAGE",
    execution_model: "NEXT_BAR_OPEN",
    test_start_ns: "120",
    test_end_ns: "300",
    initial_cash_research_units: "10000000",
    bar_count: 10,
    test_bar_count: 2,
    empty_intervals_between_bars: 0,
    equity_curve: [],
    fills: [],
    metrics: [],
    signals: [],
    execution_count: 0,
    valid: true,
    invalid_reason: "",
    history_truncated: false,
    manifest_json: "{}",
    manifest_sha256: "c".repeat(64),
    dataset_csv: "open_time_ns,open_micro,high_micro,low_micro,close_micro,volume\n",
    dataset_sha256: "a".repeat(64),
    output_sha256: "b".repeat(64),
    total_fees_research_units: "0",
    slippage_cost_research_units: "0",
    final_equity_research_units: "10000000",
    warnings: []
  };
}

it.each([
  { final_equity_research_units: "10.25" },
  { final_equity_research_units: "unavailable" },
  { saved_run_id: "unexpected/path" },
  { dataset_sha256: "truncated" },
  { manifest_sha256: "A".repeat(64) },
  { output_sha256: "f".repeat(65) },
])("refuses malformed baseline fields %j before displaying or replaying them", async fields => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...baselineResult(1), ...fields })));
  render(<SandboxResearch worldId="sandbox-default" instrumentId={1} symbol="ORE" currency="BSC" />);
  fireEvent.click(screen.getByRole("button", { name: "Run Sandbox baseline" }));
  expect(await screen.findByText("Research result cannot be displayed safely.")).toBeInTheDocument();
  expect(screen.queryByRole("button", { name: "Replay saved run" })).not.toBeInTheDocument();
});

it("displays a research result for a full-width instrument ID", async () => {
  const instrument = "18446744073709551615";
  const fetcher = vi.fn(async (_url: RequestInfo | URL, init?: RequestInit) => Response.json(init?.method === "POST" ? baselineResult(instrument) : { environment: "SANDBOX", world_id: "sandbox-default", currency: "BSC", instruments: [{ instrument_id: instrument, symbol: "ORE" }] }));
  vi.stubGlobal("fetch", fetcher);
  render(<SandboxResearchLab />);
  fireEvent.click(await screen.findByRole("button", { name: "Run Sandbox baseline" }));
  expect(await screen.findByText(new RegExp(`Instrument ${instrument} · world revision`))).toBeInTheDocument();
});
it("labels a normalized legacy saved-run view", async () => {
  const instrument = "18446744073709551615", id = "e".repeat(64);
  const result = { environment: "SANDBOX", world_id: "sandbox-default", instrument_id: instrument, archive_view_normalized: true, world_revision: 31, currency: "BSC", seed: "42", source: "SYNTHETIC_VIRTUAL_TIME", strategy: "SMA_CROSSOVER", fast_period: 1, slow_period: 2, order_quantity: 1, price_scale: 10000, slippage_ticks: 0, fee_basis_points: 0, cost_model: "ZERO_FEES_ZERO_SLIPPAGE", execution_model: "NEXT_BAR_OPEN", test_start_ns: "120", test_end_ns: "300", initial_cash_research_units: "10000000", bar_count: 10, test_bar_count: 2, empty_intervals_between_bars: 0, equity_curve: [], fills: [], metrics: [], signals: [], execution_count: 0, valid: true, invalid_reason: "", history_truncated: false, manifest_json: "{}", manifest_sha256: "c".repeat(64), dataset_csv: "open_time_ns,open_micro,high_micro,low_micro,close_micro,volume\n", dataset_sha256: "a".repeat(64), output_sha256: "b".repeat(64), total_fees_research_units: "0", slippage_cost_research_units: "0", final_equity_research_units: "10000000", warnings: [] };
  const fetcher = vi.fn(async (url: RequestInfo | URL) => String(url).endsWith("/research/runs")
    ? Response.json({ world_id: "sandbox-default", runs: [{ id, instrument_id: instrument, world_revision: 31 }] })
    : Response.json(result));
  vi.stubGlobal("fetch", fetcher);
  render(<SandboxResearch worldId="sandbox-default" instrumentId={instrument} symbol="ORE" currency="BSC" />);
  fireEvent.click(screen.getByText("Saved research runs"));
  fireEvent.click(screen.getByRole("button", { name: "Refresh saved runs" }));
  fireEvent.click(await screen.findByRole("button", { name: "Open run" }));
  expect(await screen.findByText(/This view converts a legacy numeric instrument ID/)).toHaveTextContent("original, unchanged archive bytes");
  expect(fetcher.mock.calls.some(([url]) => String(url).endsWith(`/research/runs/${id}?view=exact`))).toBe(true);
});
it("routes research through the safe alias for a legacy world", async () => {
  const route = `w-${"c".repeat(64)}`;
  const fetcher = vi.fn(async (_url: RequestInfo | URL, init?: RequestInit) => init?.method === "POST"
    ? Response.json({ message: "No finalized candles" }, { status: 422 })
    : Response.json({ environment: "SANDBOX", world_id: "legacy/world", world_route_id: route, currency: "BSC", instruments: [{ instrument_id: 1, symbol: "ORE" }] }));
  vi.stubGlobal("fetch", fetcher);
  render(<SandboxResearchLab />);
  fireEvent.click(await screen.findByRole("button", { name: "Run Sandbox baseline" }));
  expect(await screen.findByRole("alert")).toHaveTextContent("No finalized candles");
  expect(fetcher.mock.calls.some(([url, init]) => String(url) === `/api/v1/sandbox/worlds/${route}/markets/1/research/baseline` && init?.method === "POST")).toBe(true);
});
it("reloads its market catalog after an instance mismatch without retrying research", async () => {
  let instance = "a".repeat(32);
  const fetcher = vi.fn(async (_url: RequestInfo | URL, init?: RequestInit) => {
    if (init?.method === "POST") {
      instance = "b".repeat(32);
      return Response.json({ code: "SANDBOX_INSTANCE_CHANGED", message: "Refresh before retrying" }, { status: 409 });
    }
    return Response.json({ environment: "SANDBOX", world_id: "sandbox-default", instance_id: instance, currency: "BSC", instruments: [{ instrument_id: 1, symbol: "AAA" }, { instrument_id: 2, symbol: "BBB" }] });
  });
  vi.stubGlobal("fetch", fetcher);
  render(<SandboxResearchLab />);
  fireEvent.change(await screen.findByLabelText("Sandbox market"), { target: { value: "2" } });
  fireEvent.click(screen.getByRole("button", { name: "Run Sandbox baseline" }));
  await waitFor(() => expect(screen.getByLabelText("Sandbox market")).toHaveValue("1"));
  expect(fetcher.mock.calls.filter(([, init]) => init?.method === "POST")).toHaveLength(1);
});
it("runs the chosen synthetic market and identifies the snapshot", async () => {
  const fetcher = vi.fn(async (_url: RequestInfo | URL, init?: RequestInit) => Response.json(init?.method === "POST" ? {
    environment: "SANDBOX", world_id: "sandbox-default", instrument_id: 2, world_revision: 31, world_durable: true, storage_uncertain: true, currency: "BSC", seed: "42", source: "SYNTHETIC_VIRTUAL_TIME", strategy: "SMA_CROSSOVER", fast_period: 1, slow_period: 2, order_quantity: 1, price_scale: 10000, slippage_ticks: 0, fee_basis_points: 0, cost_model: "ZERO_FEES_ZERO_SLIPPAGE", execution_model: "NEXT_BAR_OPEN", test_start_ns: "120", test_end_ns: "300", initial_cash_research_units: "10000000", bar_count: 10, test_bar_count: 2, empty_intervals_between_bars: 1,
    equity_curve: [{ time_ns: "120", equity_research_units: "10000000" }, { time_ns: "300", equity_research_units: "10001" }], fills: [{ execution_id: "1", order_id: "2", time_ns: "180", side: "BUY", price_research_units: "5000", quantity: "1", fee_research_units: "0" }], metrics: [{ name: "Profit Factor", value: null, status: "NO_GROSS_LOSSES", units: "ratio", amount_research_units: null }], signals: [{ event_sequence: "4", time_ns: "120", signal_id: "sig", reason: "crossover", side: "BUY", quantity: "1", reference_price_research_units: "5000", approved: true, risk_code: "ACCEPTED" }], execution_count: 1, valid: true, invalid_reason: "", history_truncated: true, manifest_json: "{}", manifest_sha256: "c".repeat(64), dataset_csv: "open_time_ns,open_micro,high_micro,low_micro,close_micro,volume\n", dataset_sha256: "a".repeat(64), output_sha256: "b".repeat(64), total_fees_research_units: "0", slippage_cost_research_units: "0", final_equity_research_units: "10001", warnings: []
  } : { environment: "SANDBOX", world_id: "sandbox-default", instance_id: "b".repeat(32), currency: "BSC", instruments: [{ instrument_id: 1, symbol: "AAA" }, { instrument_id: 2, symbol: "BBB" }] }));
  vi.stubGlobal("fetch", fetcher);
  render(<SandboxResearchLab />);
  fireEvent.change(await screen.findByLabelText("Sandbox market"), { target: { value: "2" } });
  expect(screen.getByText(/synthetic candles for BBB/)).toBeInTheDocument();
  fireEvent.change(screen.getByLabelText("Initial cash (BSC units)"), { target: { value: "0" } });
  expect(screen.getByRole("button", { name: "Run Sandbox baseline" })).toBeDisabled();
  fireEvent.change(screen.getByLabelText("Initial cash (BSC units)"), { target: { value: "1000" } });
  fireEvent.change(screen.getByLabelText("Synthetic fee (basis points per fill)"), { target: { value: "1001" } });
  expect(screen.getByRole("button", { name: "Run Sandbox baseline" })).toBeDisabled();
  fireEvent.change(screen.getByLabelText("Synthetic fee (basis points per fill)"), { target: { value: "0" } });
  fireEvent.change(screen.getByLabelText("Adverse slippage (ticks)"), { target: { value: "11" } });
  expect(screen.getByRole("button", { name: "Run Sandbox baseline" })).toBeDisabled();
  fireEvent.change(screen.getByLabelText("Adverse slippage (ticks)"), { target: { value: "0" } });
  fireEvent.change(screen.getByLabelText("Order quantity"), { target: { value: "101" } });
  expect(screen.getByRole("button", { name: "Run Sandbox baseline" })).toBeDisabled();
  fireEvent.change(screen.getByLabelText("Order quantity"), { target: { value: "1" } });
  fireEvent.change(screen.getByLabelText("Fast SMA period"), { target: { value: "2" } });
  expect(screen.getByRole("button", { name: "Run Sandbox baseline" })).toBeDisabled();
  fireEvent.change(screen.getByLabelText("Fast SMA period"), { target: { value: "1" } });
  fireEvent.click(screen.getByRole("button", { name: "Run Sandbox baseline" }));
  expect(await screen.findByText(/Instrument 2.*world revision 31/)).toHaveTextContent("Earlier history omitted");
  expect(screen.getByRole("region", { name: "Baseline result" })).toHaveTextContent("Test executions 1");
  expect(screen.getByRole("img", { name: /Synthetic test equity from 10000000 to 10001/ })).toBeInTheDocument();
  expect(screen.getByText(/Source storage: checkpoint durability unconfirmed/)).toHaveTextContent("not proof of origin");
  expect(screen.getByText(/Seed 42.*SMA periods 1, 2.*Test virtual time/)).toHaveTextContent("[120, 300)");
  expect(screen.getByText(/Test execution costs:/)).toHaveTextContent("Slippage is included in fill prices; fees are charged separately.");
  expect(screen.getByText(/Empty one-minute intervals/)).toHaveTextContent("candles: 1");
  expect(screen.getByText(/Test-period equity change/)).toHaveTextContent("-9989999 research units · -99.90%");
  expect(screen.getByText(/Dataset SHA-256: a{64}/)).toBeInTheDocument();
  vi.stubGlobal("crypto", {});
  fireEvent.click(screen.getByRole("button", { name: "Verify dataset and manifest hashes" }));
  expect(await screen.findByText("SHA-256 verification is unavailable in this browser.")).toBeInTheDocument();
  const createObjectURL = vi.fn((_blob: Blob) => "blob:test-result");
  vi.stubGlobal("URL", { createObjectURL, revokeObjectURL: vi.fn() });
  const download = vi.spyOn(HTMLAnchorElement.prototype, "click").mockImplementation(() => {});
  fireEvent.click(screen.getByRole("button", { name: "Download research result JSON" }));
  expect(createObjectURL).toHaveBeenCalledOnce();
  expect(createObjectURL.mock.calls[0][0]).toBeInstanceOf(Blob);
  expect(download).toHaveBeenCalledOnce();
  download.mockRestore();
  fireEvent.change(screen.getByLabelText("Synthetic fee (basis points per fill)"), { target: { value: "10" } });
  expect(screen.getByText(/Inputs have changed/)).toHaveTextContent("displayed and downloadable result uses the previous settings");
  fireEvent.change(screen.getByLabelText("Synthetic fee (basis points per fill)"), { target: { value: "0" } });
  expect(screen.queryByText(/Inputs have changed/)).not.toBeInTheDocument();
  fireEvent.click(screen.getByText("Test equity path (2 points)"));
  expect(screen.getByRole("region", { name: "Test equity path" })).toHaveTextContent("10000000");
  fireEvent.click(screen.getByText("Test analytics"));
  expect(screen.getByRole("region", { name: "Synthetic test analytics" })).toHaveTextContent("Profit FactorUnavailableratioNO_GROSS_LOSSES");
  fireEvent.click(screen.getByText("Reproducibility manifest"));
  expect(screen.getByText(/Manifest SHA-256: c{64}/)).toBeInTheDocument();
  fireEvent.click(screen.getByText("Strategy signals (1)"));
  expect(screen.getByRole("region", { name: "Strategy signals" })).toHaveTextContent("Approved (ACCEPTED)");
  fireEvent.click(screen.getByText("Simulated test executions (1)"));
  expect(screen.getByRole("region", { name: "Simulated test executions" })).toHaveTextContent("BUY");
  await waitFor(() => expect(fetcher.mock.calls.some(([url, init]) => String(url).endsWith("/markets/2/research/baseline") && init?.method === "POST")).toBe(true));
  const researchPost = fetcher.mock.calls.find(([url, init]) => String(url).endsWith("/markets/2/research/baseline") && init?.method === "POST");
  expect(new Headers(researchPost?.[1]?.headers).get("X-Basalt-Instance")).toBe("b".repeat(32));
});
it("does not offer a research run for an unavailable world", async () => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ message: "World unavailable" }, { status: 503 })));
  render(<SandboxResearchLab />);
  expect(await screen.findByRole("alert")).toHaveTextContent("World unavailable");
  expect(screen.queryByRole("button", { name: "Run Sandbox baseline" })).not.toBeInTheDocument();
});
it("discovers markets in a custom world", async () => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ environment: "SANDBOX", world_id: "custom-world", currency: "BSC", instruments: [{ instrument_id: 1, symbol: "ORE" }] })));
  render(<SandboxResearchLab />);
  expect(await screen.findByLabelText("Sandbox market")).toHaveValue("1");
  expect(screen.getByText(/synthetic candles for ORE/)).toBeInTheDocument();
});
it("groups company markets by sector while keeping unregistered instruments selectable", async () => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ environment: "SANDBOX", world_id: "custom-world", currency: "BSC",
    instruments: [{ instrument_id: "1", symbol: "ORE" }, { instrument_id: "2", symbol: "TIN" }],
    companies: [{ instrument_id: "2", name: "Foundry", sector: "Materials" }] })));
  render(<SandboxResearchLab />);
  expect(await screen.findByRole("group", { name: "Materials" })).toHaveTextContent("TIN · Foundry · instrument 2");
  expect(screen.getByRole("group", { name: "Unclassified instruments" })).toHaveTextContent("ORE");
  fireEvent.change(screen.getByLabelText("Sandbox market"), { target: { value: "2" } });
  expect(screen.getByText(/synthetic candles for TIN/)).toBeInTheDocument();
});
it("saves a run and reopens it from the local archive", async () => {
  const id = "a".repeat(64);
  const result = { environment: "SANDBOX", world_id: "custom-world", instrument_id: 1, world_revision: 31, currency: "BSC", seed: "42", source: "SYNTHETIC_VIRTUAL_TIME", strategy: "SMA_CROSSOVER", fast_period: 1, slow_period: 2, order_quantity: 1, price_scale: 10000, slippage_ticks: 0, fee_basis_points: 0, cost_model: "ZERO_FEES_ZERO_SLIPPAGE", execution_model: "NEXT_BAR_OPEN", test_start_ns: "120", test_end_ns: "300", initial_cash_research_units: "10000000", bar_count: 5, test_bar_count: 3, empty_intervals_between_bars: 0, equity_curve: [], fills: [], signals: [], metrics: [], execution_count: 0, valid: true, invalid_reason: "", history_truncated: false, manifest_json: "{}", manifest_sha256: "c".repeat(64), dataset_csv: "open_time_ns,open_micro,high_micro,low_micro,close_micro,volume\n", dataset_sha256: "a".repeat(64), output_sha256: "b".repeat(64), total_fees_research_units: "0", slippage_cost_research_units: "0", final_equity_research_units: "10000000", warnings: [], imported: true, imported_file_sha256: "c".repeat(64), import_check: { input_events_match: true, output_match: true, assumptions_match: true, displayed_results_match: false } };
  const fetcher = vi.fn(async (url: RequestInfo | URL, init?: RequestInit) => {
    const path = String(url);
    if (init?.method === "DELETE") return Response.json({ deleted_run_id: id });
    if (path.endsWith(`/research/runs/${id}/replay`)) return Response.json({ saved_run_id: id, world_id: "custom-world", instrument_id: 1, input_events_match: true, output_match: true, assumptions_match: true, displayed_results_match: true, manifest_match: false, valid: true, invalid_reason: "", original_output_sha256: "b".repeat(64) });
    if (init?.method === "POST") return Response.json({ ...result, saved_run_id: id });
    if (path.endsWith(`/research/runs/${id}?view=exact`)) return Response.json(result);
    if (path.endsWith("/research/runs")) return Response.json({ world_id: "custom-world", runs: [{ id, instrument_id: 1, world_revision: 31 }] });
    return Response.json({ environment: "SANDBOX", world_id: "custom-world", currency: "BSC", instruments: [{ instrument_id: 1, symbol: "ORE" }] });
  });
  vi.stubGlobal("fetch", fetcher);
  render(<SandboxResearchLab />);
  fireEvent.click(await screen.findByLabelText("Save this run locally"));
  fireEvent.click(screen.getByRole("button", { name: "Run Sandbox baseline" }));
  expect(await screen.findByText(new RegExp(`Saved run ID: ${id}`))).toBeInTheDocument();
  const posted = fetcher.mock.calls.find(([, init]) => init?.method === "POST");
  expect(JSON.parse(String(posted?.[1]?.body)).save).toBe(true);
  fireEvent.click(screen.getByText("Saved research runs"));
  fireEvent.click(screen.getByRole("button", { name: "Refresh saved runs" }));
  fireEvent.click(await screen.findByRole("button", { name: "Open run" }));
  await waitFor(() => expect(fetcher.mock.calls.some(([url]) => String(url).endsWith(`/research/runs/${id}?view=exact`))).toBe(true));
  expect(await screen.findByText(/Instrument 1.*world revision 31/)).toBeInTheDocument();
  expect(screen.getByText(/At import:.*displayed figures differed/)).toBeInTheDocument();
  fireEvent.click(screen.getByRole("button", { name: "Replay saved run" }));
  expect(await screen.findByText(/Input events match; output matches; assumptions match; displayed figures match; complete manifest differs/)).toBeInTheDocument();
  fireEvent.click(screen.getByRole("button", { name: "Remove run" }));
  fireEvent.click(screen.getByRole("button", { name: "Keep run" }));
  expect(fetcher.mock.calls.some(([, init]) => init?.method === "DELETE")).toBe(false);
  fireEvent.click(screen.getByRole("button", { name: "Remove run" }));
  fireEvent.click(screen.getByRole("button", { name: "Confirm removal" }));
  expect(await screen.findByText(/No saved runs for this market/)).toBeInTheDocument();
  expect(fetcher.mock.calls.some(([url, init]) => String(url).endsWith(`/research/runs/${id}`) && init?.method === "DELETE")).toBe(true);
});
it("imports a selected file in bounded chunks and reports replay comparisons", async () => {
  const id = "b".repeat(64);
  const input = new TextEncoder().encode("portable research bundle");
  const file = new File([input], "run.json", { type: "application/json" });
  Object.defineProperty(file, "arrayBuffer", { value: async () => input.buffer });
  const fetcher = vi.fn(async (url: RequestInfo | URL, init?: RequestInit) => {
    if (String(url).endsWith("/research/import/chunk")) {
      const body = JSON.parse(String(init?.body));
      expect(body.offset).toBe(0);
      expect(body.hex).toBe(Array.from(input, byte => byte.toString(16).padStart(2, "0")).join(""));
      return Response.json({ received: input.length, complete: true, saved_run_id: id, instrument_id: 1, input_events_match: true, output_match: false, assumptions_match: true, displayed_results_match: false });
    }
    return Response.json({ environment: "SANDBOX", world_id: "custom-world", currency: "BSC", instruments: [{ instrument_id: 1, symbol: "ORE" }] });
  });
  vi.stubGlobal("crypto", webcrypto);
  vi.stubGlobal("fetch", fetcher);
  render(<SandboxResearchLab />);
  fireEvent.click(await screen.findByText("Saved research runs"));
  fireEvent.change(screen.getByLabelText("Import research result JSON"), { target: { files: [file] } });
  fireEvent.click(screen.getByRole("button", { name: "Import selected file" }));
  expect(await screen.findByText(/Input events match; output differs; assumptions match/)).toBeInTheDocument();
});

it("runs an exported history bundle with the selected settings and labels its source", async () => {
  const bytes = new TextEncoder().encode("exported history bundle");
  const file = new File([bytes], "history.json", { type: "application/json" });
  Object.defineProperty(file, "arrayBuffer", { value: async () => bytes.buffer });
  let runs = 0;
  const fetcher = vi.fn(async (url: RequestInfo | URL, init?: RequestInit) => {
    if (String(url).endsWith("/research/history/chunk")) {
      runs++;
      const body = JSON.parse(String(init?.body));
      expect(body.fast_period).toBe(1); expect(body.slow_period).toBe(2);
      return Response.json({ received: bytes.length, complete: true, result: {
        history_source: "IMPORTED_UNAUTHENTICATED_BUNDLE", history_file_sha256: body.sha256,
        world_id: "earlier-world", world_revision: "9007199254740993", instrument_id: "9007199254740994", currency: "BSC",
        world_durable: true, storage_uncertain: true, bar_count: 5, valid: true, invalid_reason: "", execution_count: 1,
        final_equity_research_units: "10010000", dataset_sha256: "a".repeat(64), output_sha256: (runs > 2 ? "d" : "b").repeat(64),
        fast_period: 1, slow_period: 2, order_quantity: 1, slippage_ticks: 0, fee_basis_points: 0, initial_cash_research_units: "10000000"
      } });
    }
    return Response.json({ environment: "SANDBOX", world_id: "sandbox-default", currency: "BSC", instruments: [{ instrument_id: 1, symbol: "ORE" }] });
  });
  vi.stubGlobal("crypto", webcrypto); vi.stubGlobal("fetch", fetcher);
  render(<SandboxResearchLab />);
  fireEvent.click(await screen.findByText("Run exported Sandbox history"));
  fireEvent.change(screen.getByLabelText("Sandbox history JSON"), { target: { files: [file] } });
  fireEvent.click(screen.getByRole("button", { name: "Run imported history" }));
  expect(await screen.findByText(/Claimed source world earlier-world/)).toHaveTextContent("9007199254740994");
  expect(screen.getByText(/Source storage: checkpoint durability unconfirmed/)).toBeInTheDocument();
  expect(screen.getByText(/Sandbox world was not changed/)).toBeInTheDocument();
  expect(screen.getByRole("button", { name: "Download imported history result" })).toBeEnabled();
  fireEvent.click(screen.getByRole("button", { name: "Run imported history" }));
  expect(await screen.findByText(/history file matches; dataset matches; settings match; output hash matches; manifest unavailable/)).toHaveTextContent("does not authenticate the source");
  fireEvent.click(screen.getByRole("button", { name: "Run imported history" }));
  expect(await screen.findByText(/output hash differs/)).toBeInTheDocument();
});

it("reopens a downloaded imported result only when its dataset and manifest hashes match", async () => {
  const hash = (text: string) => createHash("sha256").update(text).digest("hex");
  const dataset = "synthetic candles", manifest = "synthetic manifest";
  const result = { history_source: "IMPORTED_UNAUTHENTICATED_BUNDLE", history_file_sha256: "c".repeat(64),
    world_id: "foreign-world", world_revision: "9007199254740993", instrument_id: "9007199254740994", currency: "BSC",
    world_durable: false, storage_uncertain: false, bar_count: 5, valid: true, invalid_reason: "", execution_count: 1,
    final_equity_research_units: "10010000", dataset_csv: dataset, dataset_sha256: hash(dataset),
    manifest_json: manifest, manifest_sha256: hash(manifest), output_sha256: "b".repeat(64),
    fast_period: 1, slow_period: 2, order_quantity: 1, slippage_ticks: 0, fee_basis_points: 0, initial_cash_research_units: "10000000" };
  const makeFile = (value: unknown) => {
    const text = JSON.stringify(value), file = new File([text], "result.json", { type: "application/json" });
    Object.defineProperty(file, "text", { value: async () => text });
    return file;
  };
  const fetcher = vi.fn(async () => Response.json({ environment: "SANDBOX", world_id: "sandbox-default", currency: "BSC", instruments: [{ instrument_id: 1, symbol: "ORE" }] }));
  vi.stubGlobal("crypto", webcrypto); vi.stubGlobal("fetch", fetcher);
  render(<SandboxResearchLab />);
  fireEvent.click(await screen.findByText("Run exported Sandbox history"));
  fireEvent.change(screen.getByLabelText("Previously downloaded imported result"), { target: { files: [makeFile(result)] } });
  fireEvent.click(screen.getByRole("button", { name: "Open downloaded result" }));
  expect(await screen.findByText(/figures have not been replayed/)).toBeInTheDocument();
  expect(screen.getByText(/Claimed source world foreign-world/)).toHaveTextContent("9007199254740994");
  fireEvent.change(screen.getByLabelText("Previously downloaded imported result"), { target: { files: [makeFile({ ...result, dataset_csv: "altered" })] } });
  fireEvent.click(screen.getByRole("button", { name: "Open downloaded result" }));
  expect(await screen.findByRole("alert")).toHaveTextContent("hash does not match");
  expect(screen.queryByText(/Claimed source world foreign-world/)).not.toBeInTheDocument();
  expect(fetcher.mock.calls).toHaveLength(1);
});
