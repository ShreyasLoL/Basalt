import { cleanup, fireEvent, render, screen, waitFor } from "@testing-library/react";
import { afterEach, expect, it, vi } from "vitest";
import { SandboxResearchLab } from "./SandboxResearchLab";

afterEach(() => { cleanup(); vi.unstubAllGlobals(); });
it("runs the chosen synthetic market and identifies the snapshot", async () => {
  const fetcher = vi.fn(async (_url: RequestInfo | URL, init?: RequestInit) => Response.json(init?.method === "POST" ? {
    environment: "SANDBOX", world_id: "sandbox-default", instrument_id: 2, world_revision: 31, currency: "BSC", bar_count: 10, test_bar_count: 2,
    execution_count: 1, valid: true, invalid_reason: "", history_truncated: true, dataset_sha256: "dataset", output_sha256: "output", final_equity_research_units: "10001", warnings: []
  } : { environment: "SANDBOX", world_id: "sandbox-default", currency: "BSC", instrument_id: 1, asset_symbol: "AAA", additional_markets: [{ instrument_id: 2, asset_symbol: "BBB" }] }));
  vi.stubGlobal("fetch", fetcher);
  render(<SandboxResearchLab />);
  fireEvent.change(await screen.findByLabelText("Sandbox market"), { target: { value: "2" } });
  expect(screen.getByText(/synthetic candles for BBB/)).toBeInTheDocument();
  fireEvent.click(screen.getByRole("button", { name: "Run Sandbox baseline" }));
  expect(await screen.findByText(/Instrument 2.*world revision 31/)).toHaveTextContent("Earlier history omitted");
  expect(screen.getByText(/Dataset SHA-256: dataset/)).toBeInTheDocument();
  await waitFor(() => expect(fetcher.mock.calls.some(([url, init]) => String(url).endsWith("/markets/2/research/baseline") && init?.method === "POST")).toBe(true));
});
it("does not offer a research run for an unavailable world", async () => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ message: "World unavailable" }, { status: 503 })));
  render(<SandboxResearchLab />);
  expect(await screen.findByRole("alert")).toHaveTextContent("World unavailable");
  expect(screen.queryByRole("button", { name: "Run Sandbox baseline" })).not.toBeInTheDocument();
});
