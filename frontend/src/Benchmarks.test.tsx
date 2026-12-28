import { cleanup, fireEvent, render, screen } from "@testing-library/react";
import { afterEach, expect, it, vi } from "vitest";
import { Benchmarks } from "./Benchmarks";

const bus = {
  profile_name: "12. Slow Consumer Backpressure", implementation: "BoundedMarketEventBus",
  orders_processed: 100, throughput_ops_per_sec: 1100, total_time_ms: 91,
  p50_latency_ns: 5, p95_latency_ns: 7, p99_latency_ns: 8,
  events_accepted: 64, events_dropped: 36, queue_high_water: 64,
};

afterEach(() => {
  cleanup();
  vi.unstubAllGlobals();
});

function start(results: unknown[]) {
  vi.stubGlobal("fetch", async () => Response.json({ results }));
  render(<Benchmarks connected />);
  fireEvent.change(screen.getByLabelText("Workload"), { target: { value: "SLOW_CONSUMER" } });
  fireEvent.change(screen.getByLabelText(/count/i), { target: { value: "100" } });
  fireEvent.click(screen.getByRole("button", { name: "Run benchmark" }));
}

it("distinguishes attempted events from successful delivery and disables book comparison", async () => {
  start([bus]);
  expect(await screen.findByText("BoundedMarketEventBus")).toBeVisible();
  expect(screen.getByLabelText("Comparison")).toBeDisabled();
  expect(screen.getByLabelText("Event count")).toBeVisible();
  expect(screen.getByText(/100 requested events/)).toHaveTextContent(/event bus only/i);
  expect(screen.getByText(/64 accepted.*36 dropped.*64/i)).toBeVisible();
  fireEvent.change(screen.getByLabelText("Workload"), { target: { value: "BALANCED" } });
  expect(screen.getByLabelText("Comparison")).toBeEnabled();
  expect(screen.getByText(/100 requested events/)).toBeVisible();
});

it("does not turn missing counters on older gateways into zero drops", async () => {
  start([{ ...bus, events_accepted: undefined, events_dropped: undefined, queue_high_water: undefined }]);
  expect(await screen.findByText(/delivery counts unavailable/i)).toBeVisible();
});

it.each([
  [null], [{ ...bus, events_accepted: 90 }], [{ ...bus, p99_latency_ns: -1 }],
  [{ ...bus, throughput_ops_per_sec: "1100" }],
])("rejects invalid measurements without publishing a run (%#)", async row => {
  start([row]);
  expect(await screen.findByRole("alert")).toHaveTextContent(/invalid benchmark/i);
  expect(screen.queryByText(/Last completed run/)).toBeNull();
});
