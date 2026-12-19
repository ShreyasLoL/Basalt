import { cleanup, fireEvent, render, screen } from "@testing-library/react";
import { afterEach, expect, it, vi } from "vitest";
import { AxiomLab } from "./AxiomLab";

afterEach(() => { cleanup(); vi.unstubAllGlobals(); });

it("loads partial and complete snapshots offline and preserves the last report on failure", async () => {
  const fetch = vi.fn();
  vi.stubGlobal("fetch", fetch);
  render(<AxiomLab />);
  expect(screen.getByText(/No study open/)).toBeVisible();
  const input = screen.getByLabelText("Open report");
  function open(text: () => Promise<string>, size = 512) {
    fireEvent.change(input, { target: { files: [{ text, size }] } });
  }
  const base = { schema: 1, kind: "axiom", collection: "a".repeat(64), worker: "b".repeat(64),
    plan: '{"schema":1}', currency: "BSC", multiple: 12, selected: 0,
    groups: [{ case: "control", point: 0, n: 1, metrics: {}, effects: {} }] };
  const run = { index: 0, case: "control", seed: "0", point: 0,
    config: { traders: 25, steps: 15, sample: 3, scenario: "steady" } };
  open(async () => JSON.stringify({ ...base, detail: null, runs: [{ ...run, status: "failed",
    error: "<img src=x>" + "X".repeat(490) }] }));
  expect(screen.getByRole("status")).toHaveTextContent(/Reading local/);
  expect(await screen.findByText(/Partial result/)).toBeVisible();
  expect(screen.queryByRole("img")).toBeNull();
  open(async () => JSON.stringify({ ...base, runs: [{ ...run, status: "complete", metrics: {},
    source: { revision: "test" }, state: "c".repeat(64), build: "dev" }],
    detail: { markets: {}, companies: [], flows: [], wealth: [], cohorts: [], correlations: [] } }));
  expect(await screen.findByText("1 / 1 completed")).toBeVisible();
  fireEvent.change(screen.getByLabelText("Run diagnostics"), { target: { value: "Wealth" } });
  expect(screen.getByText(/No priced observations/)).toBeVisible();
  open(async () => "{");
  expect(await screen.findByRole("alert")).toBeVisible();
  const large = vi.fn();
  open(large, 17 * 1024 ** 2);
  expect(large).not.toHaveBeenCalled();
  expect(screen.getByText("1 / 1 completed")).toBeVisible();
  fireEvent.change(screen.getByLabelText("Recent snapshots"), { target: { value: "1" } });
  expect(screen.getByText(/Partial result/)).toBeVisible();
  expect(fetch).not.toHaveBeenCalled();
});
