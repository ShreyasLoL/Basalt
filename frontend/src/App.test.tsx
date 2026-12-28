import { cleanup, fireEvent, render, screen, waitFor } from "@testing-library/react";
import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import App from "./App";
import { ChartPanel } from "./ChartPanel";
import { useWorkstation } from "./store";
import { EMPTY_DASHBOARD } from "./types";

const legacyFixture = {
  market: {
    best_bid: 9_990,
    has_best_bid: true,
    best_ask: 10_010,
    has_best_ask: true,
    spread: 20,
    has_spread: true,
    last_trade_price: 10_000,
    has_last_trade_price: true,
    last_trade_quantity: 5,
    total_volume_traded: 25,
    active_order_count: 2,
  },
  book: {
    bids: [{ price: 9_990, total_volume: 10, order_count: 1 }],
    asks: [{ price: 10_010, total_volume: 12, order_count: 1 }],
    resting_orders: [],
  },
  trades: [],
  activity: [],
};

function jsonResponse(body: unknown, status = 200) {
  return new Response(JSON.stringify(body), {
    status,
    headers: { "Content-Type": "application/json" },
  });
}

function v1ApiFetch() {
  return vi.fn(async (input: RequestInfo | URL, init?: RequestInit) => {
    const url = String(input);
    if (url === "/api/v1/health") return jsonResponse({ schema_version: 1, state: "OK", websocket_available: false });
    if (url === "/api/v1/market/watch") return jsonResponse({ instruments: [] });
    if (url === "/api/v1/strategies") return jsonResponse({ strategies: [{ id: "strategy-rsi", name: "RSI Mean Reversion", version: "1.0", state: "STOPPED", lastSignal: null, error: null }] });
    if (url === "/api/v1/datasets") return jsonResponse({ datasets: [{ id: "dataset-42", label: "Licensed sample", source: "HISTORICAL", license: "Permitted", range: "2025", hash: "sha256:example" }] });
    if (url === "/api/v1/portfolio/1") return jsonResponse({ accountId: "1", positions: [] });
    if (url === "/api/v1/risk/1") return jsonResponse({ killSwitch: false, limits: [], rejections: [] });
    if (url === "/api/v1/system/metrics") return jsonResponse({ stages: [], eventRate: null, queueDepth: null, replacements: null, dropped: null, duplicates: null, outOfOrder: null });
    if (url === "/api/v1/backtests" && init?.method === "POST") return jsonResponse({ run_id: "run-42" }, 202);
    if (url.startsWith("/api/v1/replay/") && url.endsWith("/commands")) return jsonResponse({ accepted: true });
    return jsonResponse({ error: "not_found" }, 404);
  });
}

function readOnlyResearchApi() {
  const api = v1ApiFetch();
  const fetcher = vi.fn(async (input: RequestInfo | URL, init?: RequestInit) => {
    if (String(input) === "/api/v1/health") return jsonResponse({
      schema_version: 1, state: "OK", websocket_available: false, strategy_commands_available: false,
      market_replay_available: false, backtests_available: false, historical_bars_available: false,
    });
    return api(input, init);
  });
  vi.stubGlobal("fetch", fetcher);
  return fetcher;
}

describe("BASALT workstation", () => {
  beforeEach(() => {
    window.history.replaceState(null, "", "/?workspace=overview");
    useWorkstation.setState({ ...EMPTY_DASHBOARD, optionalStatus: {} });
    vi.stubGlobal("fetch", vi.fn(async (input: RequestInfo | URL) => {
      const url = String(input);
      if (url.includes("/api/v1/health")) return jsonResponse({ error: "not_found" }, 404);
      if (url.includes("/api/state")) return jsonResponse(legacyFixture);
      return jsonResponse({ error: "not_found" }, 404);
    }));
  });

  afterEach(() => {
    cleanup();
    vi.useRealTimers();
    vi.unstubAllGlobals();
  });

  it("opens Chronos as independent research without submitting a run on navigation", async () => {
    window.history.replaceState(null, "", "/?workspace=chronos");
    const fetcher = v1ApiFetch();
    vi.stubGlobal("fetch", fetcher);
    render(<App />);
    expect(await screen.findByRole("heading", { name: "Chronos" }, { timeout: 5000 })).toBeVisible();
    expect(screen.getByLabelText("Operating environment")).toHaveValue("Research Laboratory");
    expect(screen.getByRole("button", { name: "Run from start" })).toBeEnabled();
    expect(fetcher.mock.calls.some(([url]) => String(url).includes("/research/chronos/"))).toBe(false);
  });

  it("switches environments without rendering paper data as Sandbox state", async () => {
    window.history.replaceState(null, "", "/");
    const fetcher = vi.fn(async (input: RequestInfo | URL) => {
      const url = String(input);
      if (url === "/api/v1/sandbox/active") return jsonResponse({
        environment: "SANDBOX", world_id: "sandbox-default", revision: 1, virtual_time_ns: 1,
        currency: "BSC", asset_symbol: "ORE", durable: false, bars_truncated: false, trades_truncated: false,
        accounts: [], bids: [], asks: [], working_orders: [], trades: [], bars: [],
      });
      if (url.includes("/api/v1/health")) return jsonResponse({ error: "not_found" }, 404);
      if (url.includes("/api/state")) return jsonResponse(legacyFixture);
      return jsonResponse({ error: "not_found" }, 404);
    });
    vi.stubGlobal("fetch", fetcher);
    render(<App />);
    expect(await screen.findByText(/sandbox-default · ORE/)).toBeInTheDocument();
    expect(screen.queryByText("BASALT-SIM")).not.toBeInTheDocument();
    expect(fetcher.mock.calls.every(([url]) => !String(url).includes("/api/state"))).toBe(true);
    fireEvent.change(screen.getByLabelText("Operating environment"), { target: { value: "Real Markets" } });
    expect(await screen.findByText("BASALT-SIM")).toBeInTheDocument();
    expect(screen.queryByText(/sandbox-default · ORE/)).not.toBeInTheDocument();
    fireEvent.change(screen.getByLabelText("Operating environment"), { target: { value: "Research Laboratory" } });
    expect(screen.getByRole("heading", { name: "Strategy Lab" })).toBeInTheDocument();
    expect(screen.queryByText(/sandbox-default · ORE/)).not.toBeInTheDocument();
  });

  it("keeps the chosen environment while navigating shared system workspaces", async () => {
    window.history.replaceState(null, "", "/");
    vi.stubGlobal("fetch", vi.fn(async (input: RequestInfo | URL) => {
      if (String(input) === "/api/v1/sandbox/active") return jsonResponse({
        environment: "SANDBOX", world_id: "sandbox-default", revision: 1, virtual_time_ns: 1,
        currency: "BSC", asset_symbol: "ORE", durable: false, bars_truncated: false, trades_truncated: false,
        accounts: [], bids: [], asks: [], working_orders: [], trades: [], bars: [],
      });
      if (String(input).endsWith("/status")) return jsonResponse({ environment: "SANDBOX", world_id: "sandbox-default", scenario_name: "normal", seed: "42", virtual_time_ns: 1, revision: 1, durable: false, clock_mode: "PAUSED", speed: 1, pacing_error: "", controls: ["STEP", "PLAY", "PAUSE"], instrument_count: 12, accepted_order_count: 408, accepted_order_capacity: 100000, journal_entry_count: 20, journal_entry_capacity: 1024, automatic_checkpoint_rollover_supported: false });
      return jsonResponse({ error: "not_found" }, 404);
    }));
    render(<App />);
    await screen.findByText(/sandbox-default · ORE/);
    await screen.findByText("Seed 42");
    fireEvent.click(screen.getByRole("button", { name: "Settings" }));
    expect(screen.getByRole("region", { name: "Sandbox world controls" })).toHaveTextContent("Seed 42");
    expect(screen.getByLabelText("Operating environment")).toHaveValue("Economy Sandbox");
    expect(screen.getByText(/System diagnostics describe the local gateway/)).toBeInTheDocument();
    expect(window.location.search).toContain("environment=sandbox");
    fireEvent.popState(window);
    expect(screen.getByLabelText("Operating environment")).toHaveValue("Economy Sandbox");
    fireEvent.click(screen.getByRole("button", { name: "System Monitor" }));
    const runtime = screen.getByRole("region", { name: "Sandbox runtime" });
    const format = new Intl.NumberFormat();
    expect(runtime).toHaveTextContent("Local synthetic world · Revision 1");
    expect(runtime).toHaveTextContent(`Accepted order receipts408 / ${format.format(100000)}`);
    expect(runtime).toHaveTextContent(`Journal entries20 / ${format.format(1024)}`);
    expect(runtime).toHaveTextContent("Automatic journal rolloverUnsupported");
    expect(runtime).toHaveTextContent("Checkpoint exportUnavailable");
  });

  it("opens a watched market in the Sandbox Exchange and keeps its draft across workspaces", async () => {
    window.history.replaceState(null, "", "/");
    const emptyMarket = { bars_truncated: false, trades_truncated: false, bids: [], asks: [], working_orders: [], trades: [], bars: [] };
    const fetcher = vi.fn(async (input: RequestInfo | URL) => {
      if (String(input) === "/api/v1/sandbox/active") return jsonResponse({
        ...emptyMarket, environment: "SANDBOX", world_id: "sandbox-default", revision: 7, virtual_time_ns: 1,
        currency: "BSC", asset_symbol: "BASALT", instrument_id: 9001, durable: false, accounts: [],
        additional_markets: [{ ...emptyMarket, asset_symbol: "SLATE", instrument_id: 9002 }],
      });
      if (String(input).endsWith("/status")) return jsonResponse({ environment: "SANDBOX", world_id: "sandbox-default", scenario_name: "normal", seed: "42", virtual_time_ns: 1, revision: 7, durable: false, clock_mode: "PAUSED", speed: 1, pacing_error: "", controls: ["STEP"] });
      return jsonResponse({ error: "not_found" }, 404);
    });
    vi.stubGlobal("fetch", fetcher);
    render(<App />);
    expect(await screen.findByRole("button", { name: "View SLATE market" })).toBeInTheDocument();
    expect(screen.queryByRole("heading", { name: "Order entry" })).not.toBeInTheDocument();
    fireEvent.click(screen.getByRole("button", { name: "View SLATE market" }));
    expect(screen.getByRole("heading", { name: "Sandbox Exchange" })).toBeInTheDocument();
    expect(screen.getByRole("heading", { name: "sandbox-default · SLATE" })).toBeInTheDocument();
    expect(screen.getByRole("region", { name: "Sandbox Exchange" })).toHaveFocus();
    expect(window.location.search).toContain("workspace=sandbox-exchange");
    fireEvent.change(screen.getByLabelText("Order ID"), { target: { value: "42" } });
    fireEvent.click(screen.getByRole("button", { name: "Sandbox Ownership" }));
    expect(screen.getByRole("heading", { name: "Supply and ownership" })).toBeInTheDocument();
    expect(screen.getByRole("heading", { name: "Participant ownership" })).toBeInTheDocument();
    expect(screen.queryByRole("heading", { name: "Order entry" })).not.toBeInTheDocument();
    expect(screen.getByRole("region", { name: "Sandbox world controls" })).toHaveTextContent("Seed 42");
    window.history.replaceState(null, "", "/?workspace=sandbox-exchange");
    fireEvent.popState(window);
    expect(screen.getByLabelText("Order ID")).toHaveValue("42");
    expect(screen.getByLabelText("Market")).toHaveValue("9002");
    expect(fetcher.mock.calls.filter(([path]) => path === "/api/v1/sandbox/active")).toHaveLength(1);
    expect(fetcher.mock.calls.some(([path]) => path === "/api/state")).toBe(false);
  });

  it("opens a listed company's exact instrument in the Sandbox Exchange", async () => {
    window.history.replaceState(null, "", "/?workspace=sandbox-companies");
    const largeId = "18446744073709551615";
    const emptyMarket = { bars_truncated: false, trades_truncated: false, bids: [], asks: [], working_orders: [], trades: [], bars: [] };
    const fetcher = vi.fn(async (input: RequestInfo | URL) => {
      if (String(input) !== "/api/v1/sandbox/active") return jsonResponse({ error: "not_found" }, 404);
      return jsonResponse({ ...emptyMarket, environment: "SANDBOX", world_id: "sandbox-default", revision: 7,
        virtual_time_ns: 1, currency: "BSC", asset_symbol: "BASALT", instrument_id: 9001, durable: false, accounts: [],
        additional_markets: [{ ...emptyMarket, asset_symbol: "SLATE", instrument_id: largeId }],
        companies: [
          { company_id: 1, instrument_id: 9001, name: "Basalt Materials", sector: "Materials", outstanding_shares: "10",
            fundamental_reference: 50, last_trade_price: null, price_freshness: "NO_TRADE", market_cap_minor: null, market_cap_status: "NO_TRADE" },
          { company_id: largeId, instrument_id: largeId, name: "Slate Systems", sector: "Technology", outstanding_shares: largeId,
            fundamental_reference: 60, last_trade_price: 50, price_freshness: "STALE", market_cap_minor: null, market_cap_status: "OVERFLOW" },
        ],
        sectors: [{ sector: "Technology", company_count: 1, priced_companies: 1, market_cap_minor: null, market_cap_status: "OVERFLOW" }],
      });
    });
    vi.stubGlobal("fetch", fetcher);
    render(<App />);
    expect(await screen.findByRole("region", { name: "Basalt Materials" })).toHaveTextContent("Awaiting executions");
    fireEvent.click(screen.getByRole("button", { name: "Inspect Slate Systems" }));
    const detail = screen.getByRole("region", { name: "Slate Systems" });
    expect(detail).toHaveTextContent(new Intl.NumberFormat().format(BigInt(largeId)));
    expect(detail).toHaveTextContent(/Last committed execution\s*50 BSC minor units\s*Price freshness\s*stale/);
    expect(detail).toHaveTextContent(/Market capitalization \(BSC minor units\)\s*Overflow/);
    fireEvent.change(screen.getByLabelText("Company sector"), { target: { value: "Technology" } });
    expect(screen.queryByRole("button", { name: "Inspect Basalt Materials" })).not.toBeInTheDocument();
    expect(screen.getByRole("button", { name: "Inspect Slate Systems" })).toHaveAttribute("aria-pressed", "true");
    fireEvent.click(screen.getByRole("button", { name: "Open SLATE in Sandbox Exchange" }));
    expect(screen.getByRole("heading", { name: "Sandbox Exchange" })).toBeInTheDocument();
    expect(screen.getByLabelText("Market")).toHaveValue(largeId);
    expect(fetcher.mock.calls.filter(([path]) => path === "/api/v1/sandbox/active")).toHaveLength(1);
  });

  it("shows a real legacy simulation snapshot with its degraded provenance", async () => {
    render(<App />);
    await waitFor(() => expect(screen.getByText("BASALT-SIM")).toBeInTheDocument());
    expect(screen.getAllByText("DERIVED").length).toBeGreaterThan(0);
    expect(screen.getAllByText("DEGRADED").length).toBeGreaterThan(0);
    expect(screen.getByText("9,990 ticks")).toBeInTheDocument();
    expect(screen.getByText("10,000 ticks")).toBeInTheDocument();
    expect(screen.getByText("0 of 1 feeds OK")).toBeInTheDocument();
    expect(screen.queryByText("12,500")).not.toBeInTheDocument();
  });

  it("keeps snapshots visible without offering writes on the bundled paper gateway", async () => {
    const api = v1ApiFetch();
    const fetcher = vi.fn(async (input: RequestInfo | URL, init?: RequestInit) => {
      const url = String(input);
      if (url.endsWith("/health")) return jsonResponse({ state: "OK", websocket_available: false, paper_trading_writable: false });
      if (url.endsWith("/watch")) return jsonResponse({ instruments: [{
        instrumentId: "9001", priceUnit: "MICRO_INR", symbol: "SIM", exchange: "SIM", quality: "OK",
      }] });
      if (url.includes("/9001/snapshot")) return jsonResponse({
        book: { instrumentId: "9001", priceUnit: "MICRO_INR", bids: [], asks: [],
          restingOrders: [{ id: 73, side: "BUY", type: "LIMIT", price: 10000, remainingQuantity: 1, sequence: 1 }] },
        trades: [], activity: [],
      });
      return api(input, init);
    });
    vi.stubGlobal("fetch", fetcher);
    window.history.replaceState(null, "", "/?workspace=paper-trading");
    render(<App />);
    expect(await screen.findByRole("heading", { name: "Read-only paper account" })).toBeVisible();
    expect(screen.getByRole("rowheader", { name: "73" })).toBeVisible();
    expect(screen.queryByRole("button", { name: /Submit paper order|Cancel order/ })).toBeNull();
    fireEvent.click(screen.getByRole("button", { name: "Portfolio & Risk" }));
    expect(await screen.findByText("KILL SWITCH OFF")).toBeVisible();
    expect(screen.queryByRole("button", { name: "Emergency kill switch" })).toBeNull();
    expect(fetcher.mock.calls.every(([, init]) => !init?.method || init.method === "GET")).toBe(true);
  });

  it("uses tick prices and limits the legacy order ticket to supported choices", async () => {
    render(<App />);
    await waitFor(() => expect(screen.getByText("BASALT-SIM")).toBeInTheDocument());
    fireEvent.click(screen.getByRole("button", { name: "Market Watch" }));
    expect(screen.getAllByText("9,990 ticks").length).toBeGreaterThan(0);
    fireEvent.click(screen.getByRole("button", { name: "Paper Trading" }));
    const price = screen.getByLabelText("Limit price (ticks)");
    expect(price).toHaveAttribute("placeholder", "Integer ticks");
    expect(price).toHaveValue("");
    expect(screen.getByRole("option", { name: "POST ONLY" })).toBeDisabled();
    expect(screen.getByRole("option", { name: "FOK" })).toBeDisabled();
    fireEvent.change(price, { target: { value: "0" } });
    fireEvent.click(screen.getByRole("button", { name: "Submit paper order" }));
    expect(price).toHaveFocus();
    expect(price).toHaveAccessibleDescription("Enter a limit price from 1 to 1,000,000,000,000 ticks.");
    expect(price).toHaveAttribute("aria-invalid", "true");
  });

  it("cancels the matching resting order from a filtered queue", async () => {
    const orders = [34, 37].map(id => ({ id, side: "BUY", type: "LIMIT", price: 123, remaining_quantity: 2, sequence: id }));
    const fetch = vi.fn(async (url: RequestInfo | URL, init?: RequestInit) =>
      String(url).includes("/api/state") ? jsonResponse({ ...legacyFixture, book: { ...legacyFixture.book, resting_orders: orders } })
        : init?.method === "DELETE" ? new Response(null, { status: 204 }) : jsonResponse({}, 404));
    vi.stubGlobal("fetch", fetch);
    render(<App />);
    await screen.findByText("BASALT-SIM");
    fireEvent.click(screen.getByRole("button", { name: "Orders" }));
    fireEvent.change(screen.getByRole("searchbox", { name: "Find order ID" }), { target: { value: "37" } });
    expect(screen.queryByRole("button", { name: "Cancel order 34" })).not.toBeInTheDocument();
    fireEvent.click(screen.getByRole("button", { name: "Cancel order 37" }));
    await screen.findByText("Order 37 cancelled.");
    expect(fetch.mock.calls.some(([url, init]) => url === "/api/orders/37" && init?.method === "DELETE")).toBe(true);
  });

  it("filters executions without losing the underlying fills", async () => {
    vi.stubGlobal("fetch", async (url: RequestInfo | URL) => String(url).includes("/api/state")
      ? jsonResponse({ ...legacyFixture, trades: [{ trade_id: 13, price: 9990, quantity: 2,
        buy_order_id: 7, sell_order_id: 8, aggressor_side: "BUY" }] }) : jsonResponse({}, 404));
    render(<App />);
    await screen.findByText("BASALT-SIM");
    fireEvent.click(screen.getByRole("button", { name: "Executions" }));
    fireEvent.change(screen.getByLabelText("Aggressor"), { target: { value: "SELL" } });
    expect(screen.getByText("No matching executions")).toBeInTheDocument();
    fireEvent.click(screen.getByRole("button", { name: "Show all sides" }));
    expect(screen.getByText("#13")).toBeInTheDocument();
  });

  it("compares bid and ask quantities on a common depth scale", async () => {
    render(<App />);
    await screen.findByText("BASALT-SIM");
    fireEvent.click(screen.getByRole("button", { name: "Order Book" }));
    const bids = screen.getByRole("region", { name: "Bid depth" });
    const asks = screen.getByRole("region", { name: "Ask depth" });
    expect(parseFloat(bids.querySelector<HTMLElement>(".depth-track")!.style.width)).toBeCloseTo(100 * 10 / 12);
    expect(asks.querySelector<HTMLElement>(".depth-track")!.style.width).toBe("100%");
  });

  it("shows the selected workspace and empty-data language", async () => {
    render(<App />);
    await waitFor(() => expect(screen.getByText("BASALT-SIM")).toBeInTheDocument());
    fireEvent.click(screen.getByRole("button", { name: "Portfolio & Risk" }));
    expect(screen.getByRole("heading", { name: "Portfolio & Risk" })).toBeInTheDocument();
    expect(screen.getByText("No account data")).toBeInTheDocument();
    expect(screen.getByText("No position snapshot")).toBeInTheDocument();
  });

  it("limits the market filter to Market Watch and lets users recover from no matches", async () => {
    render(<App />);
    await waitFor(() => expect(screen.getByText("BASALT-SIM")).toBeInTheDocument());
    expect(screen.queryByRole("textbox", { name: "Filter instruments" })).not.toBeInTheDocument();

    fireEvent.click(screen.getByRole("button", { name: "Market Watch" }));
    const volume = screen.getByRole("button", { name: "Volume" });
    fireEvent.click(volume);
    expect(volume.closest("th")).toHaveAttribute("aria-sort", "descending");
    fireEvent.click(volume);
    expect(volume.closest("th")).toHaveAttribute("aria-sort", "ascending");
    const filter = screen.getByRole("textbox", { name: "Filter instruments" });
    fireEvent.change(filter, { target: { value: "no-such-instrument" } });
    expect(screen.getByText("No instruments match this filter")).toBeInTheDocument();
    fireEvent.click(screen.getByRole("button", { name: "Clear filter" }));
    expect(screen.getByRole("button", { name: /BASALT-SIM/ })).toBeInTheDocument();
  });

  it("opens a workspace URL and restores the previous destination", async () => {
    window.history.replaceState(null, "", "/?workspace=portfolio-risk");
    render(<App />);
    expect(screen.getByRole("heading", { name: "Portfolio & Risk" })).toBeInTheDocument();
    fireEvent.click(screen.getByRole("button", { name: "Executions" }));
    expect(window.location.search).toBe("?workspace=executions");
    window.history.back();
    expect(await screen.findByRole("heading", { name: "Portfolio & Risk" })).toBeInTheDocument();
  });

  it("provides a skip link and native keyboard-operable instrument selection", async () => {
    render(<App />);
    await waitFor(() => expect(screen.getByText("BASALT-SIM")).toBeInTheDocument());
    expect(screen.getByRole("link", { name: "Skip to workspace content" })).toHaveAttribute("href", "#main-content");
    fireEvent.click(screen.getByRole("button", { name: "Market Watch" }));
    expect(screen.getByRole("region", { name: "Market Watch" })).toHaveFocus();
    expect(screen.getByRole("region", { name: "Instrument quotes" })).toHaveAttribute("tabindex", "0");
    const instrument = screen.getByRole("button", { name: /BASALT-SIM/ });
    expect(instrument).toHaveAttribute("aria-pressed");
    fireEvent.click(instrument);
    expect(screen.getByRole("heading", { name: "Instrument Workstation" })).toBeInTheDocument();
  });

  it("submits a bounded benchmark and displays the returned measurement", async () => {
    const api = v1ApiFetch();
    const fetch = vi.fn((url: RequestInfo | URL, init?: RequestInit) => String(url) === "/api/benchmark"
      ? Promise.resolve(jsonResponse({ results: [{ profile_name: "Balanced", implementation: "Engine", orders_processed: 37,
        total_time_ms: 0.037, p50_latency_ns: 21, throughput_ops_per_sec: 731, p95_latency_ns: 43, p99_latency_ns: 49 }] })) : api(url, init));
    vi.stubGlobal("fetch", fetch);
    render(<App />);
    fireEvent.change(screen.getByLabelText("Operating environment"), { target: { value: "Research Laboratory" } });
    fireEvent.click(screen.getByRole("button", { name: "Benchmarks" }));
    await waitFor(() => expect(useWorkstation.getState().connected).toBe(true));
    fireEvent.change(screen.getByLabelText("Order count"), { target: { value: "37" } });
    fireEvent.click(screen.getByRole("button", { name: "Run benchmark" }));
    expect(await screen.findByText("731")).toBeInTheDocument();
    expect(screen.getByText("0.037")).toBeInTheDocument();
    expect(screen.getByRole("meter", { hidden: true })).toHaveAttribute("max", "731");
    fireEvent.change(screen.getByLabelText("Order count"), { target: { value: "100" } });
    expect(screen.getByText(/37 requested orders/)).toBeInTheDocument();
    const call = fetch.mock.calls.find(([url]) => url === "/api/benchmark");
    expect(JSON.parse(String(call?.[1]?.body))).toEqual({ profile: "BALANCED", order_count: 37, compare_baseline: true });
  });

  it("resumes a paused strategy with its server ID", async () => {
    const api = v1ApiFetch();
    const fetch = vi.fn((url: RequestInfo | URL, init?: RequestInit) => String(url) === "/api/v1/strategies"
      ? Promise.resolve(jsonResponse({ strategies: [{ id: "s/42", name: "RSI", version: "1", state: "PAUSED" }] }))
      : String(url).endsWith("/commands") ? Promise.resolve(jsonResponse({ accepted: true })) : api(url, init));
    vi.stubGlobal("fetch", fetch);
    render(<App />);
    fireEvent.change(screen.getByLabelText("Operating environment"), { target: { value: "Research Laboratory" } });
    fireEvent.click(screen.getByRole("button", { name: "Strategy Lab" }));
    const resume = await screen.findByRole("button", { name: "Resume" });
    expect(screen.getByRole("button", { name: "Pause" })).toBeDisabled();
    fireEvent.click(resume);
    await screen.findByText("Command accepted");
    const call = fetch.mock.calls.find(([url]) => url === "/api/v1/strategies/s%2F42/commands");
    expect(JSON.parse(String(call?.[1]?.body))).toEqual({ action: "resume" });
  });

  it("shows strategy metadata without lifecycle commands when the gateway is read-only", async () => {
    const fetcher = readOnlyResearchApi();
    render(<App />);
    fireEvent.change(screen.getByLabelText("Operating environment"), { target: { value: "Research Laboratory" } });
    expect(await screen.findByText("RSI Mean Reversion")).toBeVisible();
    expect(screen.getByText("Read only")).toBeVisible();
    expect(screen.queryByRole("button", { name: "Start" })).toBeNull();
    expect(fetcher.mock.calls.some(([, init]) => init?.method === "POST")).toBe(false);
  });

  it("skips unsupported research requests and offers Chronos without starting a run", async () => {
    const fetcher = readOnlyResearchApi();
    render(<App />);
    fireEvent.change(screen.getByLabelText("Operating environment"), { target: { value: "Research Laboratory" } });
    await screen.findByText("RSI Mean Reversion");
    fireEvent.click(screen.getByRole("button", { name: "Backtesting" }));
    expect(screen.getByText(/Dataset backtests are unavailable/)).toBeVisible();
    expect(screen.queryByRole("button", { name: "Run backtest" })).toBeNull();
    fireEvent.click(screen.getByRole("button", { name: "Analytics" }));
    expect(screen.queryByRole("button", { name: "Load results" })).toBeNull();
    fireEvent.click(screen.getByRole("button", { name: "Market Replay" }));
    expect(screen.queryByRole("button", { name: "Play" })).toBeNull();
    fireEvent.click(screen.getByRole("button", { name: "Open Chronos" }));
    await screen.findByRole("heading", { name: "Chronos" }, { timeout: 5000 });
    expect(fetcher.mock.calls.some(([url, init]) => String(url).endsWith("/datasets") || init?.method === "POST")).toBe(false);
  });

  it("does not request minute bars from a gateway that explicitly lacks history", async () => {
    const fetcher = readOnlyResearchApi();
    await useWorkstation.getState().refresh({ forceV1Probe: true });
    render(<ChartPanel instrumentId="9001" mode="v1" />);
    expect(screen.getByText(/does not provide one-minute bars/)).toBeVisible();
    expect(fetcher.mock.calls.some(([url]) => String(url).includes("/bars?"))).toBe(false);
  });

  it("recovers unavailable backtest inputs without reporting an empty catalog", async () => {
    const api = v1ApiFetch();
    let reads = 0;
    vi.stubGlobal("fetch", (url: RequestInfo | URL) => String(url).endsWith("/datasets") && ++reads === 1
      ? Promise.resolve(jsonResponse({ message: "Offline" }, 503)) : api(url));
    render(<App />);
    fireEvent.change(screen.getByLabelText("Operating environment"), { target: { value: "Research Laboratory" } });
    fireEvent.click(screen.getByRole("button", { name: "Backtesting" }));
    const retry = await screen.findByRole("button", { name: "Retry research inputs" });
    expect(screen.queryByText("No licensed dataset is indexed")).not.toBeInTheDocument();
    fireEvent.click(retry);
    expect(await screen.findByRole("option", { name: /Licensed sample/ })).toBeInTheDocument();
  });

  it("submits the selected dataset and strategy with the supported backtest model", async () => {
    const api = v1ApiFetch();
    let run = 0;
    const fetchSpy = vi.fn((url: RequestInfo | URL, init?: RequestInit) => url === "/api/v1/backtests"
      ? Promise.resolve(jsonResponse({ run_id: "run-" + ++run }, 202)) : api(url, init));
    vi.stubGlobal("fetch", fetchSpy);
    render(<App />);
    fireEvent.change(screen.getByLabelText("Operating environment"), { target: { value: "Research Laboratory" } });
    fireEvent.click(screen.getByRole("button", { name: "Backtesting" }));
    const dataset = await screen.findByLabelText("Dataset");
    await screen.findByRole("option", { name: /Licensed sample/ });
    fireEvent.change(dataset, { target: { value: "dataset-42" } });
    fireEvent.change(screen.getByLabelText("Strategy"), { target: { value: "strategy-rsi" } });
    fireEvent.click(screen.getByRole("button", { name: "Run backtest" }));

    await waitFor(() => expect(fetchSpy.mock.calls.some(([url, init]) => String(url) === "/api/v1/backtests" && init?.method === "POST")).toBe(true));
    const request = fetchSpy.mock.calls.find(([url, init]) => String(url) === "/api/v1/backtests" && init?.method === "POST");
    expect(JSON.parse(String(request?.[1]?.body))).toMatchObject({
      dataset_id: "dataset-42",
      strategy_id: "strategy-rsi",
      split: "chronological",
      execution_model: "BAR_APPROXIMATION_MODEL",
    });
    await screen.findByRole("button", { name: "Inspect run run-1" });
    fireEvent.click(screen.getByRole("button", { name: "Run backtest" }));
    await screen.findByRole("button", { name: "Inspect run run-2" });
    fireEvent.click(screen.getByRole("button", { name: "Inspect run run-1" }));
    expect(await screen.findByLabelText("Run ID")).toHaveValue("run-1");
    await waitFor(() => expect(fetchSpy.mock.calls.some(([url]) => url === "/api/v1/backtests/run-1")).toBe(true));
  });

  it("requires an available v1 session and applies replay speed and event sequence on demand", async () => {
    const fetchSpy = v1ApiFetch();
    vi.stubGlobal("fetch", fetchSpy);
    render(<App />);
    fireEvent.change(screen.getByLabelText("Operating environment"), { target: { value: "Research Laboratory" } });
    fireEvent.click(screen.getByRole("button", { name: "Market Replay" }));
    const session = await screen.findByLabelText("Session ID");
    fireEvent.change(session, { target: { value: "session/a" } });
    expect(screen.getByText("SESSION ID ENTERED")).toBeInTheDocument();
    fireEvent.click(screen.getByRole("button", { name: "Play" }));
    await waitFor(() => expect(screen.getByText("Replay command accepted: play")).toBeInTheDocument());

    fireEvent.change(screen.getByLabelText("Speed"), { target: { value: "5x" } });
    fireEvent.click(screen.getByRole("button", { name: "Apply speed" }));
    await waitFor(() => expect(screen.getByText("Replay command accepted: speed")).toBeInTheDocument());
    fireEvent.change(screen.getByLabelText("Target event sequence"), { target: { value: "42" } });
    fireEvent.click(screen.getByRole("button", { name: "Seek to event" }));

    await waitFor(() => expect(fetchSpy.mock.calls.filter(([url, init]) => String(url).startsWith("/api/v1/replay/") && init?.method === "POST")).toHaveLength(3));
    const commands = fetchSpy.mock.calls
      .filter(([url, init]) => String(url).startsWith("/api/v1/replay/") && init?.method === "POST")
      .map(([url, init]) => ({ url: String(url), body: JSON.parse(String(init?.body)) }));
    const replayHeaders = new Headers(fetchSpy.mock.calls.find(([url]) => String(url).includes("/replay/"))?.[1]?.headers);
    expect(replayHeaders.get("X-Request-ID")).toBeTruthy();
    expect(replayHeaders.get("Idempotency-Key")).toBe(replayHeaders.get("X-Request-ID"));
    expect(commands[0]).toMatchObject({ url: "/api/v1/replay/session%2Fa/commands", body: { action: "play" } });
    expect(commands[1]).toMatchObject({ body: { action: "speed", speed: "5x" } });
    expect(commands[2]).toMatchObject({ body: { action: "seek", position: 42 } });
    fireEvent.change(session, { target: { value: "another-session" } });
    expect(screen.queryByText("Replay command accepted: seek")).not.toBeInTheDocument();
  });

  it("does not accept a rounded sequence or carry a seek target into a different replay", async () => {
    const api = v1ApiFetch();
    vi.stubGlobal("fetch", api);
    render(<App />);
    fireEvent.change(screen.getByLabelText("Operating environment"), { target: { value: "Research Laboratory" } });
    await screen.findByText("RSI Mean Reversion");
    fireEvent.click(screen.getByRole("button", { name: "Market Replay" }));
    const session = screen.getByLabelText("Session ID");
    fireEvent.change(session, { target: { value: ".." } });
    expect.soft(session).toHaveAttribute("aria-invalid", "true");
    expect.soft(screen.queryByText("SESSION ID ENTERED")).toBeNull();
    expect.soft(screen.getByRole("button", { name: "Play" })).toBeDisabled();
    fireEvent.change(session, { target: { value: "first" } });
    expect(session).not.toHaveAttribute("aria-invalid", "true");
    const target = screen.getByLabelText("Target event sequence");
    const seek = screen.getByRole("button", { name: "Seek to event" });
    for (const value of ["1.00000000000000001", "1e2", "9007199254740992"]) {
      fireEvent.change(target, { target: { value } });
      expect.soft(seek).toBeDisabled();
      expect.soft(target).toHaveAttribute("aria-invalid", "true");
    }
    fireEvent.change(target, { target: { value: "0" } });
    expect(seek).toBeEnabled();
    fireEvent.change(session, { target: { value: "second" } });
    expect(seek).toBeDisabled();
    expect(api.mock.calls.some(([, init]) => init?.method === "POST")).toBe(false);
  });

  it("keeps replay transport disabled in legacy mode", async () => {
    render(<App />);
    await waitFor(() => expect(useWorkstation.getState().mode).toBe("legacy"));
    fireEvent.change(screen.getByLabelText("Operating environment"), { target: { value: "Research Laboratory" } });
    fireEvent.click(screen.getByRole("button", { name: "Market Replay" }));
    expect(screen.getByRole("button", { name: "Play" })).toBeDisabled();
    expect(screen.getByText("Replay commands are unavailable until the REST v1 service is connected.")).toBeInTheDocument();
  });

  it("reports an inactive kill switch when the risk API explicitly says it is off", async () => {
    vi.stubGlobal("fetch", v1ApiFetch());
    render(<App />);
    fireEvent.click(screen.getByRole("button", { name: "Portfolio & Risk" }));
    expect(await screen.findByText("KILL SWITCH OFF")).toBeInTheDocument();
    expect(screen.getByText("No open positions")).toBeInTheDocument();
  });

  it("reads run metrics by encoded ID and preserves missing values", async () => {
    const api = v1ApiFetch();
    vi.stubGlobal("fetch", (url: RequestInfo | URL) => String(url) === "/api/v1/backtests/run%2F42"
      ? Promise.resolve(jsonResponse({ status: "COMPLETED", metrics: [
        { name: "Sharpe", units: "ratio", value: null, status: "INSUFFICIENT_RETURN_SAMPLES" },
        { name: "Total Return", units: "fraction", value: 0.0321, status: "OK" }] })) : api(url));
    render(<App />);
    fireEvent.change(screen.getByLabelText("Operating environment"), { target: { value: "Research Laboratory" } });
    fireEvent.click(screen.getByRole("button", { name: "Analytics" }));
    fireEvent.change(screen.getByLabelText("Run ID"), { target: { value: "run/42" } });
    const load = screen.getByRole("button", { name: "Load results" });
    await waitFor(() => expect(load).toBeEnabled());
    fireEvent.click(load);
    expect(await screen.findByText("INSUFFICIENT_RETURN_SAMPLES")).toBeInTheDocument();
    expect(screen.getByText("0.0321")).toBeInTheDocument();
  });

  it("keeps analytics empty until a completed run exists", () => {
    render(<App />);
    fireEvent.change(screen.getByLabelText("Operating environment"), { target: { value: "Research Laboratory" } });
    fireEvent.click(screen.getByRole("button", { name: "Analytics" }));
    expect(screen.getByLabelText("Run ID")).toHaveValue("");
    expect(screen.queryByRole("region", { name: "Run metrics" })).toBeNull();
    expect(screen.getByText("Metric definitions")).toBeInTheDocument();
  });

  it("makes zero /api/v1 calls between 30s re-probe intervals in legacy mode", async () => {
    vi.useFakeTimers();
    const fetchSpy = vi.fn(async (input: RequestInfo | URL) => {
      const url = String(input);
      if (url.includes("/api/v1/health")) return jsonResponse({ error: "not_found" }, 404);
      if (url.includes("/api/state")) return jsonResponse(legacyFixture);
      return jsonResponse({ error: "not_found" }, 404);
    });
    vi.stubGlobal("fetch", fetchSpy);

    render(<App />);
    await vi.advanceTimersByTimeAsync(10);
    expect(useWorkstation.getState().mode).toBe("legacy");

    const v1CallsAfterInitialProbe = fetchSpy.mock.calls.filter(([input]) =>
      String(input).includes("/api/v1"),
    ).length;
    expect(v1CallsAfterInitialProbe).toBe(1);

    fetchSpy.mockClear();

    await vi.advanceTimersByTimeAsync(29_000);
    const v1CallsBetweenIntervals = fetchSpy.mock.calls.filter(([input]) =>
      String(input).includes("/api/v1"),
    ).length;
    const legacyCallsBetweenIntervals = fetchSpy.mock.calls.filter(([input]) =>
      String(input).includes("/api/state"),
    ).length;
    expect(v1CallsBetweenIntervals).toBe(0);
    expect(legacyCallsBetweenIntervals).toBeGreaterThanOrEqual(29);

    await vi.advanceTimersByTimeAsync(1_000);
    const v1CallsAfterReprobeWindow = fetchSpy.mock.calls.filter(([input]) =>
      String(input).includes("/api/v1/health"),
    ).length;
    expect(v1CallsAfterReprobeWindow).toBe(1);
  });

  it("offers a fresh request after the v1 history endpoint fails", async () => {
    const fetch = vi.fn().mockResolvedValueOnce(jsonResponse({ message: "History unavailable" }, 404))
      .mockResolvedValueOnce(jsonResponse({ bars: [] }));
    vi.stubGlobal("fetch", fetch);
    render(<ChartPanel instrumentId="1" mode="v1" />);
    fireEvent.click(await screen.findByRole("button", { name: "Retry history" }));
    expect(await screen.findByText("No bars are available for this instrument and interval.")).toBeInTheDocument();
    expect(fetch).toHaveBeenCalledTimes(2);
  });

  it("retries an unreadable inventory without exposing provider credentials", async () => {
    const api = v1ApiFetch();
    let lookups = 0;
    vi.stubGlobal("fetch", (url: RequestInfo | URL) => String(url).endsWith("/data-sources")
      ? Promise.resolve(jsonResponse(++lookups === 1 ? {} : { providers: [{ id: "p", name: "Adapter", state: "READY",
        quality: "OK", source: "CACHED", subscriptions: 7, token: "private-fixture-token" }] })) : api(url));
    render(<App />);
    fireEvent.click(screen.getByRole("button", { name: "Data Sources" }));
    fireEvent.click(await screen.findByRole("button", { name: "Retry providers" }));
    expect(await screen.findByText("Adapter")).toBeInTheDocument();
    expect(screen.queryByText("private-fixture-token")).not.toBeInTheDocument();
  });

  it.each([{ state: {} }, { source: ["invalid"] }, { quality: "unknown" }, { subscriptions: -1 }])(
    "offers a retry for malformed provider fields %j", async patch => {
      const api = v1ApiFetch();
      const provider = { id: "p", name: "Adapter", state: "READY", quality: "OK", source: "CACHED", ...patch };
      vi.stubGlobal("fetch", (url: RequestInfo | URL) => String(url).endsWith("/data-sources")
        ? Promise.resolve(jsonResponse({ providers: [provider] })) : api(url));
      render(<App />);
      fireEvent.click(screen.getByRole("button", { name: "Data Sources" }));
      expect(await screen.findByRole("button", { name: "Retry providers" })).toBeEnabled();
      expect(screen.queryByText("Adapter")).toBeNull();
    },
  );

  it("distinguishes loading providers from a confirmed empty inventory", async () => {
    let release!: (response: Response) => void;
    const providers = new Promise<Response>(resolve => { release = resolve; });
    const api = v1ApiFetch();
    vi.stubGlobal("fetch", (url: RequestInfo | URL) => String(url).endsWith("/data-sources") ? providers : api(url));
    render(<App />);
    fireEvent.click(screen.getByRole("button", { name: "Data Sources" }));
    await waitFor(() => expect(screen.getByText("Loading provider inventory…")).toBeInTheDocument());
    expect(screen.queryByText("No provider adapters connected")).not.toBeInTheDocument();
    release(jsonResponse({ providers: [] }));
    expect(await screen.findByText("No provider adapters connected")).toBeInTheDocument();
  });

  it("shows a clear no-history message in ChartPanel in legacy mode without fetching /bars", () => {
    const fetchSpy = vi.fn(async () => jsonResponse({ error: "not_found" }, 404));
    vi.stubGlobal("fetch", fetchSpy);

    render(<ChartPanel instrumentId="SIM:LEGACY" mode="legacy" />);
    expect(screen.getByText(/no history in legacy mode/i)).toBeInTheDocument();
    expect(fetchSpy).not.toHaveBeenCalled();
  });

  it("does not trigger an extra refresh burst when switching workspaces within the same environment", async () => {
    const api = v1ApiFetch();
    const fetchSpy = vi.fn(api);
    vi.stubGlobal("fetch", fetchSpy);
    render(<App />);
    await screen.findByRole("heading", { name: "Overview" });
    const healthCountBefore = fetchSpy.mock.calls.filter(([input]) =>
      String(input).endsWith("/api/v1/health"),
    ).length;

    fireEvent.click(screen.getByRole("button", { name: "Market Watch" }));
    fireEvent.click(screen.getByRole("button", { name: "Order Book" }));
    await screen.findByRole("heading", { name: "Order Book" });

    const healthCountAfter = fetchSpy.mock.calls.filter(([input]) =>
      String(input).endsWith("/api/v1/health"),
    ).length;
    expect(healthCountAfter).toBe(healthCountBefore);
  });

  it("sorts out-of-order bars and deduplicates colliding timestamps in ChartPanel", async () => {
    const setData = vi.fn();
    const fitContent = vi.fn();
    const remove = vi.fn();
    vi.doMock("lightweight-charts", () => ({
      ColorType: { Solid: "solid" },
      CandlestickSeries: "Candlestick",
      createChart: () => ({
        addSeries: () => ({ setData }),
        timeScale: () => ({ fitContent, setVisibleLogicalRange: vi.fn() }),
        remove,
      }),
    }));
    vi.stubGlobal("fetch", vi.fn().mockResolvedValueOnce(jsonResponse({
      bars: [
        { open_time_ns: 1_700_000_120_000_000_000, open_micro: 20_000, high_micro: 22_000, low_micro: 19_000, close_micro: 21_000 },
        { open_time_ns: 1_700_000_060_900_000_000, open_micro: 11_000, high_micro: 14_000, low_micro: 10_000, close_micro: 13_000 },
        { open_time_ns: 1_700_000_060_100_000_000, open_micro: 10_000, high_micro: 12_000, low_micro: 9_000, close_micro: 11_000 },
      ],
    })));
    try {
      render(<ChartPanel instrumentId="1" mode="v1" />);
      await waitFor(() => expect(setData).toHaveBeenCalledTimes(1));
      const submitted = setData.mock.calls[0][0] as Array<{ time: number; close: number }>;
      expect(submitted.map(bar => bar.time)).toEqual([1_700_000_060, 1_700_000_120]);
      expect.soft(submitted[0].close).toBe(1.3);
      expect.soft(screen.queryByText("Historical bars (2)")).toBeInTheDocument();
      expect.soft(screen.queryByText("1 minute · 2 bars")).toBeInTheDocument();
      const rows = screen.getAllByRole("row", { hidden: true });
      expect(rows.slice(1).map(row => row.lastElementChild?.textContent)).toEqual(["₹1.30", "₹2.10"]);
    } finally {
      vi.doUnmock("lightweight-charts");
    }
  });

  it("drops malformed bars before plotting in ChartPanel and uses deduplicated range count", async () => {
    const setData = vi.fn();
    const setVisibleLogicalRange = vi.fn();
    vi.doMock("lightweight-charts", () => ({
      ColorType: { Solid: "solid" },
      CandlestickSeries: "Candlestick",
      createChart: () => ({
        addSeries: () => ({ setData }),
        timeScale: () => ({ fitContent: vi.fn(), setVisibleLogicalRange }),
        remove: vi.fn(),
      }),
    }));
    const bars = Array.from({ length: 32 }, (_, i) => ({
      open_time_ns: (1_700_000_000 + Math.floor(i / 2) * 60) * 1_000_000_000,
      open_micro: 10_000, high_micro: 12_000, low_micro: 9_000, close_micro: 11_000,
    }));
    vi.stubGlobal("fetch", vi.fn().mockResolvedValueOnce(jsonResponse({
      bars: [
        null,
        { open_time_ns: null, open_micro: 1, high_micro: 2, low_micro: 1, close_micro: 2 },
        { open_time_ns: 1_700_003_000_000_000_000, open_micro: 10, high_micro: 9, low_micro: 8, close_micro: 8 },
        { open_time_ns: 1_700_004_000_000_000_000, open_micro: 10, high_micro: 11, low_micro: 9, close_micro: 8 },
        ...bars,
      ],
    })));
    try {
      render(<ChartPanel instrumentId="1" mode="v1" />);
      await waitFor(() => expect(setData).toHaveBeenCalledTimes(1));
      const submitted = setData.mock.calls[0][0] as Array<{ time: number }>;
      expect(submitted).toHaveLength(16);
      expect(screen.queryByRole("button", { name: "Last 30 bars" })).toBeNull();
    } finally {
      vi.doUnmock("lightweight-charts");
    }
  });
});
