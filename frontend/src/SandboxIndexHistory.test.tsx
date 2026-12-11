import { cleanup, fireEvent, render, screen } from "@testing-library/react";
import { afterEach, expect, it, vi } from "vitest";
import { SandboxIndexHistory } from "./SandboxIndexHistory";

afterEach(() => { cleanup(); vi.unstubAllGlobals(); });
const instance = "a".repeat(32);
const indices = [{ index_id: 1, name: "Broad", company_ids: [1, 2] }];
const result = { world_id: "world", world_route_id: "world", instance_id: instance, index_id: "1", revision: "9", virtual_time_ns: "120000000000", interval_ns: "60000000000", storage_uncertain: false, source_history_truncated: true, earlier_points_omitted: false, points: [
  { start_ns: "0", value: null, status: "MISSING_PRICES", priced_companies: 1 },
  { start_ns: "60000000000", value: "18446744073709551615", status: "AVAILABLE", priced_companies: 2 },
] };
const view = () => <SandboxIndexHistory path="/api/v1/sandbox/worlds/world" worldId="world" routeId="world" instanceId={instance} revision={10} indices={indices} />;

it("loads bounded historical values and labels incomplete and older observations", async () => {
  const fetcher = vi.fn(async (_input: RequestInfo | URL) => Response.json(result)); vi.stubGlobal("fetch", fetcher);
  render(view()); fireEvent.click(screen.getByRole("button", { name: "Load index history" }));
  expect(await screen.findByText(new Intl.NumberFormat().format(18446744073709551615n))).toBeInTheDocument();
  expect(screen.getByText(/Constituent candle history is truncated/)).toHaveTextContent("World revision differs");
  expect(screen.getByRole("img", { name: "Broad index history" })).toBeInTheDocument();
  expect(screen.getByText("missing prices")).toBeInTheDocument();
  expect(String(fetcher.mock.calls[0][0])).toContain("/indices/1/history");
});

it("breaks the chart at unavailable observations while keeping exact large values", async () => {
  const points = [
    { start_ns: "0", value: "18446744073709551614", status: "AVAILABLE", priced_companies: 2 },
    { start_ns: "60000000000", value: null, status: "OVERFLOW", priced_companies: 2 },
    { start_ns: "120000000000", value: "18446744073709551615", status: "AVAILABLE", priced_companies: 2 },
  ];
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...result, virtual_time_ns: "180000000000", points })));
  render(view()); fireEvent.click(screen.getByRole("button", { name: "Load index history" }));
  const chart = await screen.findByRole("img", { name: "Broad index history" });
  const lines = chart.querySelectorAll(".sandbox-index-chart-line");
  expect(lines).toHaveLength(2);
  expect(lines[0]).toHaveAttribute("d", "M 20 150"); expect(lines[1]).toHaveAttribute("d", "M 980 10");
});

it("rejects history from a different world instance", async () => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...result, instance_id: "b".repeat(32) })));
  render(view()); fireEvent.click(screen.getByRole("button", { name: "Load index history" }));
  expect(await screen.findByRole("alert")).toHaveTextContent("could not be verified");
});
