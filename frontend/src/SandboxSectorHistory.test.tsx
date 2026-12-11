import { cleanup, fireEvent, render, screen } from "@testing-library/react";
import { afterEach, expect, it, vi } from "vitest";
import { SandboxSectorHistory } from "./SandboxSectorHistory";

afterEach(() => { cleanup(); vi.unstubAllGlobals(); });
const instance = "a".repeat(32);
const sectors = [{ sector: "Energy & Materials", company_count: 2 }];
const result = { world_id: "world", world_route_id: "world", instance_id: instance, sector: sectors[0].sector, currency: "BSC", company_count: 2, revision: "9", virtual_time_ns: "120000000000", interval_ns: "60000000000", storage_uncertain: false, source_history_truncated: true, earlier_points_omitted: false, points: [
  { start_ns: "0", market_cap_minor: null, status: "MISSING_PRICES", priced_companies: 1 },
  { start_ns: "60000000000", market_cap_minor: "18446744073709551615", status: "AVAILABLE", priced_companies: 2 },
] };
const view = () => <SandboxSectorHistory path="/api/v1/sandbox/worlds/world" worldId="world" routeId="world" instanceId={instance} revision={10} currency="BSC" sectors={sectors} />;

it("shows exact sector capitalization with provenance and encoded sector selection", async () => {
  const fetcher = vi.fn(async (_input: RequestInfo | URL) => Response.json(result)); vi.stubGlobal("fetch", fetcher);
  render(view()); fireEvent.click(screen.getByRole("button", { name: "Load sector history" }));
  expect(await screen.findByText(new Intl.NumberFormat().format(18446744073709551615n))).toBeInTheDocument();
  expect(screen.getByText(/Constituent candle history is truncated/)).toHaveTextContent("World revision differs");
  expect(screen.getByRole("img", { name: "Energy & Materials sector capitalization history" })).toBeInTheDocument();
  expect(screen.getByRole("region", { name: "Sector history values" })).toHaveTextContent("missing prices");
  expect(String(fetcher.mock.calls[0][0])).toContain("?sector=Energy%20%26%20Materials");
});

it("rejects a response for another currency", async () => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...result, currency: "USD" })));
  render(view()); fireEvent.click(screen.getByRole("button", { name: "Load sector history" }));
  expect(await screen.findByRole("alert")).toHaveTextContent("could not be verified");
});

it("compares the first and last retained sector observations without implying a daily return", async () => {
  const points = [
    { start_ns: "0", market_cap_minor: "1000", status: "AVAILABLE", priced_companies: 2 },
    { start_ns: "60000000000", market_cap_minor: "877", status: "AVAILABLE", priced_companies: 2 },
  ];
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...result, points })));
  render(view()); fireEvent.click(screen.getByRole("button", { name: "Load sector history" }));
  const chart = await screen.findByRole("img", { name: "Energy & Materials sector capitalization history" });
  expect(chart.parentElement).toHaveTextContent("−123 BSC minor units (−12.30% truncated to two decimals)");
  expect(chart.parentElement).toHaveTextContent("This is not a daily return");
});

it("does not compute a percentage from a zero baseline", async () => {
  const points = [
    { start_ns: "0", market_cap_minor: "0", status: "AVAILABLE", priced_companies: 2 },
    { start_ns: "60000000000", market_cap_minor: "1", status: "AVAILABLE", priced_companies: 2 },
  ];
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...result, points })));
  render(view()); fireEvent.click(screen.getByRole("button", { name: "Load sector history" }));
  const chart = await screen.findByRole("img", { name: "Energy & Materials sector capitalization history" });
  expect(chart.parentElement).toHaveTextContent("+1 BSC minor units (percentage unavailable: zero baseline)");
});
