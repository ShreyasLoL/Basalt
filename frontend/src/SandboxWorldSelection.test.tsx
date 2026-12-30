import { act, cleanup, fireEvent, render, screen, waitFor } from "@testing-library/react";
import { afterEach, expect, it, vi } from "vitest";
import { SandboxWorldProvider, SandboxWorldSelector, useSandboxSelection } from "./SandboxWorldSelection";
import { fetchSandbox } from "./sandboxApi";
import { SANDBOX_INSTANCE_CHANGED } from "./sandboxSignals";
import { createHash, webcrypto } from "node:crypto";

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

it("creates the Emerald Exchange with balanced issuance and a separate manual account", async () => {
  let created = false;
  const fetcher = vi.fn(async (_input: RequestInfo | URL, init?: RequestInit) => {
    if (init?.method === "POST") {
      created = true;
      return Response.json({ world_id: id, world_route_id: id, instance_id: instance, durable: false, revision: 0 });
    }
    return Response.json({ ...registry(created ? [defaultWorld, otherWorld] : [defaultWorld]), genesis_import_supported: true });
  });
  vi.stubGlobal("fetch", fetcher);
  render(<SandboxWorldProvider><SandboxWorldSelector /><Current /></SandboxWorldProvider>);
  fireEvent.click(await screen.findByText("Create a world"));
  expect(screen.getByLabelText("Configuration")).toHaveValue("EMERALD");
  fireEvent.change(screen.getByLabelText("World name"), { target: { value: "test" } });
  fireEvent.click(screen.getByRole("button", { name: "Create volatile world" }));
  expect(await screen.findByText(`Selected: ${id}`)).toBeInTheDocument();
  const post = fetcher.mock.calls.find(([, init]) => init?.method === "POST");
  const { genesis, name } = JSON.parse(String(post?.[1]?.body));
  expect(name).toBe("test");
  expect(genesis).toMatchObject({ currency: "EMERALD", currency_decimals: 0, asset_symbol: "DIAMOND", issued_assets: 512 });
  const [rare] = genesis.additional_instruments;
  expect(rare).toMatchObject({ symbol: "NETHERITE", issued_assets: 64 });
  const sum = (rows: number[][], column: number) => rows.reduce((n, row) => n + row[column], 0);
  expect(sum(genesis.allocations, 1)).toBe(genesis.issued_cash);
  expect(sum(genesis.allocations, 2)).toBe(genesis.issued_assets);
  expect(sum(rare.allocations, 1)).toBe(rare.issued_assets);
  expect(genesis.allocations[0]).toEqual([1, 1024, 32]);
  expect(rare.allocations[0]).toEqual([1, 4]);
  expect(genesis.participants).toHaveLength(8);
  for (const [participant, , , reference, , , instrument] of genesis.participants) {
    expect(participant).not.toBe(1);
    expect(reference).toBe(instrument === genesis.instrument_id ? 8 : 64);
  }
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
  fireEvent.click(screen.getByText("Create a world"));
  fireEvent.change(screen.getByLabelText("World name"), { target: { value: "test" } });
  fireEvent.click(screen.getByRole("button", { name: "Create volatile world" }));
  expect(await screen.findByText(`Selected: ${id}`)).toBeInTheDocument();
  await waitFor(() => expect(screen.getByLabelText("World")).toHaveValue(id));
  fireEvent.change(screen.getByLabelText("World"), { target: { value: "" } });
  expect(screen.getByText("Selected: default")).toBeInTheDocument();
});

it("preserves full-width issuance in the simple economy", async () => {
  let worlds = [defaultWorld];
  const fetcher = vi.fn(async (_input: RequestInfo | URL, init?: RequestInit) => {
    if (init?.method === "POST") {
      const raw = String(init.body);
      expect(raw).toContain('"issued_cash":9223372036854775807');
      expect(raw).toContain('"issued_assets":18446744073709551615');
      expect(raw).toContain('"allocations":[[1,9223372036854775807,0],[2,0,18446744073709551615]]');
      worlds = [defaultWorld, otherWorld];
      return Response.json({ world_id: id, world_route_id: id, instance_id: instance, durable: false, revision: 0 });
    }
    return Response.json(registry(worlds));
  });
  vi.stubGlobal("fetch", fetcher);
  render(<SandboxWorldProvider><SandboxWorldSelector /><Current /></SandboxWorldProvider>);
  await screen.findByLabelText("World");
  fireEvent.click(screen.getByText("Create a world"));
  fireEvent.change(screen.getByLabelText("World name"), { target: { value: "test" } });
  fireEvent.change(screen.getByLabelText("Cash supply (minor units)"), { target: { value: "9223372036854775808" } });
  fireEvent.click(screen.getByRole("button", { name: "Create volatile world" }));
  expect(screen.getByRole("alert")).toHaveTextContent("supported ranges");
  expect(fetcher).toHaveBeenCalledTimes(1);
  fireEvent.change(screen.getByLabelText("Cash supply (minor units)"), { target: { value: "9223372036854775807" } });
  fireEvent.change(screen.getByLabelText("Asset supply"), { target: { value: "18446744073709551615" } });
  fireEvent.change(screen.getByLabelText("Price increment (minor units)"), { target: { value: "1000000000001" } });
  fireEvent.click(screen.getByRole("button", { name: "Create volatile world" }));
  expect(screen.getByRole("alert")).toHaveTextContent("Price increment must be");
  expect(fetcher).toHaveBeenCalledTimes(1);
  fireEvent.change(screen.getByLabelText("Price increment (minor units)"), { target: { value: "1000000000000" } });
  fireEvent.click(screen.getByRole("button", { name: "Create volatile world" }));
  expect(await screen.findByText(`Selected: ${id}`)).toBeInTheDocument();
});

it("sends imported genesis integer tokens without rounding", async () => {
  const contents = '{"version":1,"world_id":"old","seed":18446744073709551615}';
  const file = new File([contents], "genesis.json", { type: "application/json" });
  Object.defineProperty(file, "text", { value: async () => contents });
  let worlds = [defaultWorld];
  const fetcher = vi.fn(async (_input: RequestInfo | URL, init?: RequestInit) => {
    if (init?.method === "POST") {
      expect(String(init.body)).toContain('"seed":18446744073709551615');
      expect(String(init.body)).toContain('"name":"test"');
      expect(new Headers(init.headers).get("X-Basalt-Instance")).toBe(instance);
      worlds = [defaultWorld, otherWorld];
      return Response.json({ world_id: id, world_route_id: id, instance_id: instance, durable: false, revision: 0 });
    }
    return Response.json({ ...registry(worlds), genesis_import_supported: true });
  });
  vi.stubGlobal("fetch", fetcher);
  render(<SandboxWorldProvider><SandboxWorldSelector /><Current /></SandboxWorldProvider>);
  await screen.findByLabelText("World");
  fireEvent.click(screen.getByText("Create a world"));
  fireEvent.change(screen.getByLabelText("World name"), { target: { value: "test" } });
  fireEvent.change(screen.getByLabelText("Configuration"), { target: { value: "GENESIS" } });
  fireEvent.change(screen.getByLabelText("Genesis JSON"), { target: { files: [file] } });
  fireEvent.submit(screen.getByLabelText("Genesis JSON").closest("form")!);
  expect(await screen.findByText(`Selected: ${id}`)).toBeInTheDocument();
});

it("rejects oversized genesis files without submitting them", async () => {
  const file = new File(["x".repeat(60_001)], "large.json", { type: "application/json" });
  const fetcher = vi.fn(async () => Response.json({ ...registry(), genesis_import_supported: true }));
  vi.stubGlobal("fetch", fetcher);
  render(<SandboxWorldProvider><SandboxWorldSelector /><Current /></SandboxWorldProvider>);
  await screen.findByLabelText("World");
  fireEvent.click(screen.getByText("Create a world"));
  fireEvent.change(screen.getByLabelText("World name"), { target: { value: "test" } });
  fireEvent.change(screen.getByLabelText("Configuration"), { target: { value: "GENESIS" } });
  fireEvent.change(screen.getByLabelText("Genesis JSON"), { target: { files: [file] } });
  fireEvent.submit(screen.getByLabelText("Genesis JSON").closest("form")!);
  expect(await screen.findByRole("alert")).toHaveTextContent("no larger than 60,000 bytes");
  expect(fetcher).toHaveBeenCalledTimes(1);
});

it("uploads a large genesis in bounded checked chunks", async () => {
  const text = " ".repeat(70_000) + '{"version":1,"seed":18446744073709551615}', bytes = new TextEncoder().encode(text);
  const file = new File([bytes], "large.json", { type: "application/json" });
  Object.defineProperty(file, "arrayBuffer", { value: async () => bytes.buffer });
  const hash = createHash("sha256").update(bytes).digest("hex");
  let worlds = [defaultWorld], received = 0, chunks = 0, transfer = "";
  const fetcher = vi.fn(async (input: RequestInfo | URL, init?: RequestInit) => {
    if (String(input).endsWith("/genesis-import/chunk")) {
      const body = JSON.parse(String(init?.body));
      if (!transfer) transfer = body.transfer_id;
      expect(transfer).toMatch(/^[0-9a-f]{32}$/); expect(body.transfer_id).toBe(transfer);
      expect(body.sha256).toBe(hash); expect(body.offset).toBe(received); expect(body.hex.length).toBeLessThanOrEqual(32768);
      received += body.hex.length / 2; chunks++;
      return Response.json({ received, complete: received === bytes.length });
    }
    if (init?.method === "POST") {
      expect(JSON.parse(String(init.body))).toEqual({ storage: "VOLATILE", name: "test", genesis_upload_sha256: hash, genesis_transfer_id: transfer });
      worlds = [defaultWorld, otherWorld];
      return Response.json({ world_id: id, world_route_id: id, instance_id: instance, durable: false, revision: 0 });
    }
    return Response.json({ ...registry(worlds), genesis_import_supported: true, genesis_chunk_import_supported: true, genesis_transfer_id_supported: true });
  });
  vi.stubGlobal("crypto", webcrypto); vi.stubGlobal("fetch", fetcher);
  render(<SandboxWorldProvider><SandboxWorldSelector /><Current /></SandboxWorldProvider>);
  await screen.findByLabelText("World");
  fireEvent.click(screen.getByText("Create a world"));
  fireEvent.change(screen.getByLabelText("World name"), { target: { value: "test" } });
  fireEvent.change(screen.getByLabelText("Configuration"), { target: { value: "GENESIS" } });
  fireEvent.change(screen.getByLabelText("Genesis JSON"), { target: { files: [file] } });
  fireEvent.submit(screen.getByLabelText("Genesis JSON").closest("form")!);
  expect(await screen.findByText(`Selected: ${id}`)).toBeInTheDocument();
  expect(chunks).toBe(5);
});

it("cancels a failed genesis upload without creating a world", async () => {
  const bytes = new TextEncoder().encode(" ".repeat(70_001));
  const file = new File([bytes], "large.json", { type: "application/json" });
  Object.defineProperty(file, "arrayBuffer", { value: async () => bytes.buffer });
  const fetcher = vi.fn(async (input: RequestInfo | URL, init?: RequestInit) => {
    if (String(input).endsWith("/genesis-import/chunk")) throw new Error("Upload interrupted");
    if (String(input).endsWith("/genesis-import/cancel")) return Response.json({ discarded: true });
    if (init?.method === "POST") throw new Error("Unexpected world creation");
    return Response.json({ ...registry(), genesis_import_supported: true, genesis_chunk_import_supported: true });
  });
  vi.stubGlobal("crypto", webcrypto); vi.stubGlobal("fetch", fetcher);
  render(<SandboxWorldProvider><SandboxWorldSelector /><Current /></SandboxWorldProvider>);
  await screen.findByLabelText("World");
  fireEvent.click(screen.getByText("Create a world"));
  fireEvent.change(screen.getByLabelText("World name"), { target: { value: "test" } });
  fireEvent.change(screen.getByLabelText("Configuration"), { target: { value: "GENESIS" } });
  fireEvent.change(screen.getByLabelText("Genesis JSON"), { target: { files: [file] } });
  fireEvent.submit(screen.getByLabelText("Genesis JSON").closest("form")!);
  expect(await screen.findByRole("alert")).toHaveTextContent("Upload interrupted");
  await waitFor(() => expect(fetcher.mock.calls.some(([input]) => String(input).endsWith("/genesis-import/cancel"))).toBe(true));
  expect(screen.getByText("Selected: default")).toBeInTheDocument();
});

it("lets the user cancel an in-flight genesis upload", async () => {
  const bytes = new TextEncoder().encode(" ".repeat(70_001));
  const file = new File([bytes], "large.json", { type: "application/json" });
  Object.defineProperty(file, "arrayBuffer", { value: async () => bytes.buffer });
  let transfer = "";
  const fetcher = vi.fn(async (input: RequestInfo | URL, init?: RequestInit) => {
    if (String(input).endsWith("/genesis-import/chunk")) { transfer = JSON.parse(String(init?.body)).transfer_id; return await new Promise<Response>((_resolve, reject) => {
      init?.signal?.addEventListener("abort", () => reject(new DOMException("Aborted", "AbortError")), { once: true });
    }); }
    if (String(input).endsWith("/genesis-import/cancel")) { expect(transfer).toMatch(/^[0-9a-f]{32}$/); expect(JSON.parse(String(init?.body)).transfer_id).toBe(transfer); return Response.json({ discarded: true }); }
    if (init?.method === "POST") throw new Error("Unexpected world creation");
    return Response.json({ ...registry(), genesis_import_supported: true, genesis_chunk_import_supported: true, genesis_transfer_id_supported: true });
  });
  vi.stubGlobal("crypto", webcrypto); vi.stubGlobal("fetch", fetcher);
  render(<SandboxWorldProvider><SandboxWorldSelector /><Current /></SandboxWorldProvider>);
  await screen.findByLabelText("World");
  fireEvent.click(screen.getByText("Create a world"));
  fireEvent.change(screen.getByLabelText("World name"), { target: { value: "test" } });
  fireEvent.change(screen.getByLabelText("Configuration"), { target: { value: "GENESIS" } });
  fireEvent.change(screen.getByLabelText("Genesis JSON"), { target: { files: [file] } });
  fireEvent.submit(screen.getByLabelText("Genesis JSON").closest("form")!);
  await waitFor(() => expect(fetcher.mock.calls.some(([input]) => String(input).endsWith("/genesis-import/chunk"))).toBe(true));
  fireEvent.click(screen.getByRole("button", { name: "Cancel upload" }));
  expect(await screen.findByRole("alert")).toHaveTextContent("Genesis upload cancelled.");
  await waitFor(() => expect(fetcher.mock.calls.some(([input]) => String(input).endsWith("/genesis-import/cancel"))).toBe(true));
  expect(screen.getByText("Selected: default")).toBeInTheDocument();
});

it("creates a world from a server-advertised scenario", async () => {
  let worlds = [defaultWorld];
  const fetcher = vi.fn(async (_input: RequestInfo | URL, init?: RequestInit) => {
    if (init?.method === "POST") {
      expect(JSON.parse(String(init.body))).toEqual({ storage: "VOLATILE", name: "test", scenario: "sector-shock", seed: "18446744073709551615", warmup_steps: 20 });
      worlds = [defaultWorld, otherWorld];
      return Response.json({ world_id: id, world_route_id: id, instance_id: instance, durable: false, revision: 20, warmup_steps: 20 });
    }
    return Response.json({ ...registry(worlds), scenario_presets: ["normal", "sector-shock"], scenario_seed_supported: true, scenario_warmup_supported: true });
  });
  vi.stubGlobal("fetch", fetcher);
  render(<SandboxWorldProvider><SandboxWorldSelector /><Current /></SandboxWorldProvider>);
  await screen.findByLabelText("World");
  fireEvent.click(screen.getByText("Create a world"));
  fireEvent.change(screen.getByLabelText("World name"), { target: { value: "test" } });
  fireEvent.change(screen.getByLabelText("Configuration"), { target: { value: "SCENARIO" } });
  fireEvent.change(screen.getByLabelText("Scenario"), { target: { value: "sector-shock" } });
  fireEvent.change(screen.getByLabelText("Scenario seed"), { target: { value: "18446744073709551615" } });
  fireEvent.click(screen.getByRole("button", { name: "Create volatile world" }));
  expect(await screen.findByText(`Selected: ${id}`)).toBeInTheDocument();
});

it("uses the legacy preset request when seed control is not advertised", async () => {
  let worlds = [defaultWorld];
  const fetcher = vi.fn(async (_input: RequestInfo | URL, init?: RequestInit) => {
    if (init?.method === "POST") {
      expect(JSON.parse(String(init.body))).toEqual({ storage: "VOLATILE", name: "test", scenario: "normal" });
      worlds = [defaultWorld, otherWorld];
      return Response.json({ world_id: id, world_route_id: id, instance_id: instance, durable: false, revision: 0 });
    }
    return Response.json({ ...registry(worlds), scenario_presets: ["normal"] });
  });
  vi.stubGlobal("fetch", fetcher);
  render(<SandboxWorldProvider><SandboxWorldSelector /><Current /></SandboxWorldProvider>);
  await screen.findByLabelText("World");
  fireEvent.click(screen.getByText("Create a world"));
  fireEvent.change(screen.getByLabelText("World name"), { target: { value: "test" } });
  fireEvent.change(screen.getByLabelText("Configuration"), { target: { value: "SCENARIO" } });
  expect(screen.queryByLabelText("Scenario seed")).not.toBeInTheDocument();
  fireEvent.click(screen.getByRole("button", { name: "Create volatile world" }));
  expect(await screen.findByText(`Selected: ${id}`)).toBeInTheDocument();
});

it("rejects warm-up values outside the supported range", async () => {
  const fetcher = vi.fn(async () => Response.json({ ...registry(), scenario_presets: ["normal"], scenario_warmup_supported: true }));
  vi.stubGlobal("fetch", fetcher);
  render(<SandboxWorldProvider><SandboxWorldSelector /><Current /></SandboxWorldProvider>);
  await screen.findByLabelText("World");
  fireEvent.click(screen.getByText("Create a world"));
  fireEvent.change(screen.getByLabelText("World name"), { target: { value: "test" } });
  fireEvent.change(screen.getByLabelText("Configuration"), { target: { value: "SCENARIO" } });
  fireEvent.change(screen.getByLabelText("Warm-up steps"), { target: { value: "201" } });
  fireEvent.click(screen.getByRole("button", { name: "Create volatile world" }));
  expect(await screen.findByRole("alert")).toHaveTextContent("0 through 200");
  expect(fetcher).toHaveBeenCalledTimes(1);
});

it.each([
  { ...registry([defaultWorld, { ...otherWorld, world_id: `v-${instance}-`, world_route_id: `v-${instance}-` }]) },
  registry([{ ...defaultWorld, world_id: id }, otherWorld]),
  { ...registry(), worlds: [{ ...defaultWorld, world_id: `d-${instance}-saved` }], archived_worlds: [`d-${instance}-saved`] },
])("rejects ambiguous or incomplete registry identities %#", async payload => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json(payload)));
  render(<SandboxWorldProvider><SandboxWorldSelector /></SandboxWorldProvider>);
  expect(await screen.findByText(/world list cannot be displayed safely/)).toBeInTheDocument();
  expect(screen.queryByLabelText("World")).not.toBeInTheDocument();
});

it("rejects unsafe registry data before offering a world", async () => {
  vi.stubGlobal("fetch", vi.fn(async () => Response.json(registry([defaultWorld, { ...otherWorld, world_route_id: "../foreign" }]))));
  render(<SandboxWorldProvider><SandboxWorldSelector /><Current /></SandboxWorldProvider>);
  expect(await screen.findByText(/world list cannot be displayed safely/)).toBeInTheDocument();
  expect(screen.queryByLabelText("World")).not.toBeInTheDocument();
});

it("creates a checkpoint-backed world and offers recovered worlds from prior instances", async () => {
  const oldId = `d-${"b".repeat(32)}-previous`, newId = `d-${instance}-test`;
  let worlds = [defaultWorld, { world_id: oldId, world_route_id: oldId, durable: true, default: false }];
  const fetcher = vi.fn(async (_input: RequestInfo | URL, init?: RequestInit) => {
    if (init?.method === "POST") {
      const body = JSON.parse(String(init.body));
      expect(body.storage).toBe("DURABLE"); expect(body.genesis.world_id).toBe(newId);
      worlds = [...worlds, { world_id: newId, world_route_id: newId, durable: true, default: false }];
      return Response.json({ world_id: newId, world_route_id: newId, instance_id: instance, durable: true, revision: 0 });
    }
    return Response.json({ ...registry(worlds), durable_world_creation_supported: true });
  });
  vi.stubGlobal("fetch", fetcher);
  render(<SandboxWorldProvider><SandboxWorldSelector /><Current /></SandboxWorldProvider>);
  fireEvent.change(await screen.findByLabelText("World"), { target: { value: oldId } });
  expect(screen.getByText(`Selected: ${oldId}`)).toBeInTheDocument();
  expect(screen.getByRole("button", { name: "Remove selected world" })).toBeInTheDocument();
  fireEvent.click(screen.getByText("Create a world"));
  fireEvent.change(screen.getByLabelText("Storage"), { target: { value: "DURABLE" } });
  fireEvent.change(screen.getByLabelText("World name"), { target: { value: "test" } });
  fireEvent.click(screen.getByRole("button", { name: "Create checkpoint-backed world" }));
  expect(await screen.findByText(`Selected: ${newId}`)).toBeInTheDocument();
  await waitFor(() => expect(screen.getByLabelText("World")).toHaveValue(newId));
});

it.each(["remove", "restore"])("releases a pending %s when the server instance changes", async action => {
  const archived = `d-${instance}-saved`;
  const replacement = "b".repeat(32);
  const nextId = `v-${replacement}-next`;
  let finish!: (response: Response) => void;
  const pending = new Promise<Response>(resolve => { finish = resolve; });
  let restarted = false;
  const fetcher = vi.fn(async (_url: RequestInfo | URL, init?: RequestInit) => {
    if (init?.method === "DELETE" || init?.method === "POST") return pending;
    if (!restarted) return Response.json({ ...registry([defaultWorld, otherWorld]), archived_worlds: [archived] });
    return Response.json({
      ...registry([defaultWorld, { ...otherWorld, world_id: nextId, world_route_id: nextId }]),
      instance_id: replacement, archived_worlds: [archived],
    });
  });
  vi.stubGlobal("fetch", fetcher);
  render(<SandboxWorldProvider><SandboxWorldSelector /><Current /></SandboxWorldProvider>);
  const selector = await screen.findByLabelText("World");
  if (action === "remove") {
    fireEvent.change(selector, { target: { value: id } });
    fireEvent.click(screen.getByRole("button", { name: "Remove selected world" }));
    fireEvent.click(screen.getByRole("button", { name: "Confirm removal" }));
  } else {
    fireEvent.click(screen.getByText("Archived worlds"));
    fireEvent.click(screen.getByRole("button", { name: "Restore world" }));
  }
  expect(selector).toBeDisabled();
  restarted = true;
  fireEvent(window, new CustomEvent(SANDBOX_INSTANCE_CHANGED, { detail: instance }));
  await screen.findByRole("option", { name: new RegExp(nextId) });
  expect(screen.getByLabelText("World")).toBeEnabled();
  fireEvent.change(screen.getByLabelText("World"), { target: { value: nextId } });
  const requests = fetcher.mock.calls.length;
  await act(async () => {
    finish(Response.json({ message: "stale operation" }, { status: 409 }));
  });
  expect(screen.getByText(`Selected: ${nextId}`)).toBeInTheDocument();
  expect(screen.queryByText(/stale operation/)).not.toBeInTheDocument();
  expect(fetcher).toHaveBeenCalledTimes(requests);
});

it("archives and restores a checkpoint-backed world", async () => {
  const durableId = `d-${instance}-durable`;
  const entry = { world_id: durableId, world_route_id: durableId, durable: true, default: false };
  let worlds = [defaultWorld, entry], archived: string[] = [];
  const fetcher = vi.fn(async (input: RequestInfo | URL, init?: RequestInit) => {
    if (init?.method === "DELETE") {
      worlds = [defaultWorld]; archived = [durableId];
      return Response.json({ world_id: durableId, deleted: true, archived: true });
    }
    if (init?.method === "POST") {
      expect(String(input)).toBe(`/api/v1/sandbox/worlds/${durableId}/restore`);
      expect(new Headers(init.headers).get("X-Basalt-Instance")).toBe(instance);
      worlds = [defaultWorld, entry]; archived = [];
      return Response.json({ world_id: durableId, world_route_id: durableId, instance_id: instance, restored: true });
    }
    return Response.json({ ...registry(worlds), durable_world_creation_supported: true, archived_worlds: archived });
  });
  vi.stubGlobal("fetch", fetcher);
  render(<SandboxWorldProvider><SandboxWorldSelector /><Current /></SandboxWorldProvider>);
  fireEvent.change(await screen.findByLabelText("World"), { target: { value: durableId } });
  fireEvent.click(screen.getByRole("button", { name: "Remove selected world" }));
  expect(screen.getByText(/Its checkpoint remains on disk/)).toBeInTheDocument();
  fireEvent.click(screen.getByRole("button", { name: "Confirm removal" }));
  expect(await screen.findByText("Selected: default")).toBeInTheDocument();
  fireEvent.click(await screen.findByText("Archived worlds"));
  fireEvent.click(screen.getByRole("button", { name: "Restore world" }));
  expect(await screen.findByText(`Selected: ${durableId}`)).toBeInTheDocument();
});

it("identifies legacy archives without a checkpoint checksum", async () => {
  const archived = `d-${instance}-old`;
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...registry(), archived_worlds: [archived], legacy_archived_worlds: [archived], archived_checkpoint_export_supported: true, archived_world_metadata: [{ world_id: archived, revision: "9007199254740993", checkpoint_sha256: null }] })));
  render(<SandboxWorldProvider><SandboxWorldSelector /><Current /></SandboxWorldProvider>);
  fireEvent.click(await screen.findByText("Archived worlds"));
  expect(screen.getByText("· Legacy archive without a checkpoint checksum")).toBeInTheDocument();
  expect(screen.getByText(/do not authenticate a checkpoint/)).toBeInTheDocument();
  expect(screen.getByText("Revision 9007199254740993")).toBeInTheDocument();
  expect(screen.getByRole("link", { name: "Download archived checkpoint" })).toHaveAttribute("href", `/api/v1/sandbox/worlds/${archived}/archive/checkpoint.bcp?instance_id=${instance}`);
});

it("displays a checksum for a verified archived checkpoint", async () => {
  const archived = `d-${instance}-signed`, hash = "b".repeat(64);
  vi.stubGlobal("fetch", vi.fn(async () => Response.json({ ...registry(), archived_worlds: [archived], legacy_archived_worlds: [], archived_world_metadata: [{ world_id: archived, revision: "42", checkpoint_sha256: hash }] })));
  render(<SandboxWorldProvider><SandboxWorldSelector /><Current /></SandboxWorldProvider>);
  fireEvent.click(await screen.findByText("Archived worlds"));
  expect(screen.getByText(hash)).toBeInTheDocument();
  expect(screen.getByText(/Revision 42/)).toBeInTheDocument();
});

it("reports an unknown creation outcome and refreshes the list", async () => {
  const fetcher = vi.fn(async (_input: RequestInfo | URL, init?: RequestInit) => {
    if (init?.method === "POST") throw new Error("connection lost");
    return Response.json(registry());
  });
  vi.stubGlobal("fetch", fetcher);
  render(<SandboxWorldProvider><SandboxWorldSelector /><Current /></SandboxWorldProvider>);
  await screen.findByLabelText("World");
  fireEvent.click(screen.getByText("Create a world"));
  fireEvent.change(screen.getByLabelText("World name"), { target: { value: "test" } });
  fireEvent.click(screen.getByRole("button", { name: "Create volatile world" }));
  expect(await screen.findByRole("alert")).toHaveTextContent("outcome is unknown");
  await waitFor(() => expect(fetcher.mock.calls.filter(([, init]) => !init?.method).length).toBeGreaterThan(1));
  expect(screen.getByText("Selected: default")).toBeInTheDocument();
});

it("requires confirmation before removing a selected volatile world", async () => {
  let worlds = [defaultWorld, otherWorld];
  const fetcher = vi.fn(async (input: RequestInfo | URL, init?: RequestInit) => {
    if (init?.method === "DELETE") {
      expect(String(input)).toBe(`/api/v1/sandbox/worlds/${id}`);
      expect(new Headers(init.headers).get("X-Basalt-Instance")).toBe(instance);
      expect(init.body).toBe("{}");
      worlds = [defaultWorld];
      return Response.json({ world_id: id, deleted: true });
    }
    return Response.json(registry(worlds));
  });
  vi.stubGlobal("fetch", fetcher);
  render(<SandboxWorldProvider><SandboxWorldSelector /><Current /></SandboxWorldProvider>);
  fireEvent.change(await screen.findByLabelText("World"), { target: { value: id } });
  fireEvent.click(screen.getByRole("button", { name: "Remove selected world" }));
  fireEvent.click(screen.getByRole("button", { name: "Keep world" }));
  expect(fetcher.mock.calls.some(([, init]) => init?.method === "DELETE")).toBe(false);
  fireEvent.click(screen.getByRole("button", { name: "Remove selected world" }));
  fireEvent.click(screen.getByRole("button", { name: "Confirm removal" }));
  expect(await screen.findByText("Selected: default")).toBeInTheDocument();
  await waitFor(() => expect(screen.queryByRole("option", { name: /test · volatile/ })).not.toBeInTheDocument());
  expect(fetcher.mock.calls.filter(([, init]) => init?.method === "DELETE")).toHaveLength(1);
});

it("reports an unknown removal outcome even if refresh finds the world gone", async () => {
  let worlds = [defaultWorld, otherWorld];
  vi.stubGlobal("fetch", vi.fn(async (_input: RequestInfo | URL, init?: RequestInit) => {
    if (init?.method === "DELETE") { worlds = [defaultWorld]; throw new Error("connection lost"); }
    return Response.json(registry(worlds));
  }));
  render(<SandboxWorldProvider><SandboxWorldSelector /><Current /></SandboxWorldProvider>);
  fireEvent.change(await screen.findByLabelText("World"), { target: { value: id } });
  fireEvent.click(screen.getByRole("button", { name: "Remove selected world" }));
  fireEvent.click(screen.getByRole("button", { name: "Confirm removal" }));
  expect(await screen.findByRole("alert")).toHaveTextContent("outcome is unknown");
  expect(await screen.findByText("Selected: default")).toBeInTheDocument();
  expect(screen.getByRole("alert")).toHaveTextContent("outcome is unknown");
});

it("retains the selection when the server refuses removal of a busy world", async () => {
  const fetcher = vi.fn(async (_input: RequestInfo | URL, init?: RequestInit) => init?.method === "DELETE"
    ? Response.json({ code: "WORLD_BUSY", message: "World is in use; try removal again after current requests finish" }, { status: 409 })
    : Response.json(registry([defaultWorld, otherWorld])));
  vi.stubGlobal("fetch", fetcher);
  render(<SandboxWorldProvider><SandboxWorldSelector /><Current /></SandboxWorldProvider>);
  fireEvent.change(await screen.findByLabelText("World"), { target: { value: id } });
  fireEvent.click(screen.getByRole("button", { name: "Remove selected world" }));
  fireEvent.click(screen.getByRole("button", { name: "Confirm removal" }));
  expect(await screen.findByRole("alert")).toHaveTextContent("World is in use");
  expect(screen.getByText(`Selected: ${id}`)).toBeInTheDocument();
  expect(fetcher.mock.calls.filter(([, init]) => init?.method === "DELETE")).toHaveLength(1);
});
