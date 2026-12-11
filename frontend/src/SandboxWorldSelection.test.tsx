import { cleanup, fireEvent, render, screen, waitFor } from "@testing-library/react";
import { afterEach, expect, it, vi } from "vitest";
import { SandboxWorldProvider, SandboxWorldSelector, useSandboxSelection } from "./SandboxWorldSelection";
import { fetchSandbox } from "./sandboxApi";
import { SANDBOX_INSTANCE_CHANGED } from "./sandboxSignals";

afterEach(() => { cleanup(); vi.unstubAllGlobals(); });
const instance = "a".repeat(32);
const id = `v-${instance}-test`;
const defaultWorld = { world_id: "default", world_route_id: "default", durable: true, default: true };
const otherWorld = { world_id: id, world_route_id: id, durable: false, default: false };
const registry = (worlds = [defaultWorld]) => ({ environment: "SANDBOX", instance_id: instance, worlds });
function Current() { const { target } = useSandboxSelection(); return <p>Selected: {target?.worldId ?? "default"}</p>; }

function SelectionControls() {
  const { select } = useSandboxSelection();
  return <><Current /><button onClick={() => select({ worldId: id, routeId: id, instanceId: instance })}>Select test world</button>
    <button onClick={() => void fetchSandbox("/test", instance).catch(() => {})}>Request stale world</button></>;
}

it("invalidates a selected world on an instance mismatch even when the selector is unmounted", async () => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ code: "SANDBOX_INSTANCE_CHANGED", message: "Restarted" }, { status: 409 })));
  render(<SandboxWorldProvider><SelectionControls /></SandboxWorldProvider>);
  fireEvent.click(screen.getByText("Select test world"));
  expect(screen.getByText(`Selected: ${id}`)).toBeInTheDocument();
  fireEvent.click(screen.getByText("Request stale world"));
  expect(await screen.findByText("Selected: default")).toBeInTheDocument();
});

it("does not invalidate a current selection for an older instance's delayed response", () => {
  render(<SandboxWorldProvider><SelectionControls /></SandboxWorldProvider>);
  fireEvent.click(screen.getByText("Select test world"));
  fireEvent(window, new CustomEvent(SANDBOX_INSTANCE_CHANGED, { detail: "b".repeat(32) }));
  expect(screen.getByText(`Selected: ${id}`)).toBeInTheDocument();
});

it("creates and selects a separately allocated volatile world", async () => {
  let worlds = [defaultWorld];
  const fetcher = vi.fn(async (_input: RequestInfo | URL, init?: RequestInit) => {
    if (init?.method === "POST") {
      const body = JSON.parse(String(init.body));
      expect(body.storage).toBe("VOLATILE");
      expect(body.genesis.world_id).toBe(id);
      expect(body.genesis.allocations).toEqual([[1, 1000, 0], [2, 0, 10]]);
      expect(new Headers(init.headers).get("X-Basalt-Instance")).toBe(instance);
      worlds = [defaultWorld, otherWorld];
      return Response.json({ world_id: id, world_route_id: id, instance_id: instance, durable: false, revision: 0 });
    }
    return Response.json(registry(worlds));
  });
  vi.stubGlobal("fetch", fetcher);
  render(<SandboxWorldProvider><SandboxWorldSelector /><Current /></SandboxWorldProvider>);
  expect(await screen.findByLabelText("World")).toBeInTheDocument();
  fireEvent.click(screen.getByText("Create a volatile world"));
  fireEvent.change(screen.getByLabelText("World name"), { target: { value: "test" } });
  fireEvent.click(screen.getByRole("button", { name: "Create volatile world" }));
  expect(await screen.findByText(`Selected: ${id}`)).toBeInTheDocument();
  await waitFor(() => expect(screen.getByLabelText("World")).toHaveValue(id));
  fireEvent.change(screen.getByLabelText("World"), { target: { value: "" } });
  expect(screen.getByText("Selected: default")).toBeInTheDocument();
});

it("rejects unsafe registry data before offering a world", async () => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json(registry([defaultWorld, { ...otherWorld, world_route_id: "../foreign" }]))));
  render(<SandboxWorldProvider><SandboxWorldSelector /><Current /></SandboxWorldProvider>);
  expect(await screen.findByText(/world list cannot be displayed safely/)).toBeInTheDocument();
  expect(screen.queryByLabelText("World")).not.toBeInTheDocument();
});

it("reports an unknown creation outcome and refreshes the list", async () => {
  const fetcher = vi.fn(async (_input: RequestInfo | URL, init?: RequestInit) => {
    if (init?.method === "POST") throw new Error("connection lost");
    return Response.json(registry());
  });
  vi.stubGlobal("fetch", fetcher);
  render(<SandboxWorldProvider><SandboxWorldSelector /><Current /></SandboxWorldProvider>);
  await screen.findByLabelText("World");
  fireEvent.click(screen.getByText("Create a volatile world"));
  fireEvent.change(screen.getByLabelText("World name"), { target: { value: "test" } });
  fireEvent.click(screen.getByRole("button", { name: "Create volatile world" }));
  expect(await screen.findByRole("alert")).toHaveTextContent("outcome is unknown");
  await waitFor(() => expect(fetcher.mock.calls.filter(([, init]) => !init?.method).length).toBeGreaterThan(1));
  expect(screen.getByText("Selected: default")).toBeInTheDocument();
});
