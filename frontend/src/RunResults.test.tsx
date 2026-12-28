import { cleanup, fireEvent, render, screen } from "@testing-library/react";
import { afterEach, expect, it, vi } from "vitest";
import { RunResults } from "./RunResults";

afterEach(() => {
  cleanup();
  vi.unstubAllGlobals();
});

it.each([
  { run_id: "different" },
  { status: {} },
  { metrics: [null] },
  { metrics: [{ name: "Turnover", value: "NaN", units: "ratio", status: "OK" }] },
  { manifest: { dataset: { id: ["first", "second"] } } },
  { manifest: { result_hashes: { output_sha256: {} } } },
  {},
])("rejects malformed or mismatched run reports (%#)", async report => {
  vi.stubGlobal("fetch", async () => Response.json(report));
  render(<RunResults initialId="run-1" connected />);
  expect(await screen.findByRole("alert")).toHaveTextContent(/run report/i);
  expect(screen.queryByText(/Run run-1/)).toBeNull();
});

it("clears the previous manifest when a second lookup returns no content", async () => {
  vi.stubGlobal("fetch", vi.fn()
    .mockResolvedValueOnce(Response.json({ run_id: "a", status: "COMPLETED",
      manifest: { dataset: { id: "prices" }, result_hashes: { output_sha256: "abc" } } }))
    .mockResolvedValueOnce(new Response(null, { status: 204 })));
  render(<RunResults initialId="a" connected />);
  expect(await screen.findByText("prices")).toBeVisible();
  expect(screen.getByText("abc")).toBeVisible();
  fireEvent.change(screen.getByLabelText("Run ID"), { target: { value: "b" } });
  fireEvent.click(screen.getByRole("button", { name: "Load results" }));
  expect(await screen.findByRole("alert")).toHaveTextContent(/run report/i);
  expect(screen.queryByText("prices")).toBeNull();
});
