import { checkpointFixture } from "./test/checkpoint";
import { afterEach, expect, it, vi } from "vitest";
import { pack, unpack } from "./bundle";
import type { Session } from "./useSession";

function run(digit:string) {
  const checkpoint = checkpointFixture({ sha256: digit.repeat(64), config: { version: 1, population: 36, autonomous: false } });
  const result = { schema:1, status:"horizon", checkpoint, summary:{}, trace:[],
    observed:{ waiting:{} }, inspection: { next_ns: null, actors:[{}], markets:[], orders:[], fills:[] } };
  return { result, offset:0, until:"1000" } as unknown as Session;
}
afterEach(() => vi.unstubAllGlobals());
it("restores only after both comparison checkpoints reproduce", async () => {
  const a = run("a"), b = run("b");
  const raw = JSON.stringify(pack(a,b));
  const send = vi.fn().mockResolvedValueOnce(Response.json(a.result)).mockResolvedValueOnce(Response.json(a.result))
    .mockResolvedValueOnce(Response.json(a.result)).mockResolvedValueOnce(Response.json(b.result));
  vi.stubGlobal("fetch",send);
  await expect(unpack(raw,new AbortController().signal)).rejects.toThrow(/diverged/);
  const restored = await unpack(raw,new AbortController().signal);
  expect(restored.baseline.result.checkpoint).toEqual(a.result.checkpoint);
  expect(restored.current.result.checkpoint).toEqual(b.result.checkpoint);
});
it("rejects duplicate comparison keys before starting native work", async () => {
  const send = vi.fn();
  vi.stubGlobal("fetch",send);
  const raw = JSON.stringify(pack(run("a"),run("b"))).replace('"baseline":','"baseline":0,"baseline":');
  await expect(unpack(raw,new AbortController().signal)).rejects.toThrow();
  expect(send).not.toHaveBeenCalled();
});

it("reports missing arms as file errors before contacting the server", async () => {
  const send = vi.fn();
  vi.stubGlobal("fetch",send);
  for (const field of ["baseline","current"]) {
    const input = { ...pack(run("a"),run("b")), [field]:undefined };
    await expect(unpack(JSON.stringify(input),new AbortController().signal)).rejects.toThrow(/requires both/);
  }
  expect(send).not.toHaveBeenCalled();
});

it("checks replay metadata even when the supplied digest matches", async () => {
  const a = run("a"), b = run("b");
  const data = JSON.parse(JSON.stringify(pack(a,b)));
  data.current.checkpoint.time_ns = "120";
  vi.stubGlobal("fetch", vi.fn().mockResolvedValueOnce(Response.json(a.result))
    .mockResolvedValueOnce(Response.json(b.result)));
  await expect(unpack(JSON.stringify(data),new AbortController().signal)).rejects.toThrow(/diverged/);
});

it("accepts reordered object members in a portable comparison", async () => {
  const a = run("a"), b = run("b");
  const data = JSON.parse(JSON.stringify(pack(a,b)));
  data.current.checkpoint.config = Object.fromEntries(Object.entries(b.result.checkpoint.config).reverse());
  vi.stubGlobal("fetch", vi.fn().mockResolvedValueOnce(Response.json(a.result))
    .mockResolvedValueOnce(Response.json(b.result)));
  const restored = await unpack(JSON.stringify(data),new AbortController().signal);
  expect(restored.current.result.checkpoint).toEqual(b.result.checkpoint);
});
