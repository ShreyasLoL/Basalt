import { createHash, webcrypto } from "node:crypto";
import { afterEach, expect, it, vi } from "vitest";
import { uploadResearchFile } from "./researchUpload";

afterEach(() => vi.unstubAllGlobals());

function transfer(size: number, reply: (path: string, init: RequestInit) => unknown) {
  vi.stubGlobal("crypto", webcrypto);
  const bytes = new Uint8Array(size).fill(0x61);
  const file = new File([bytes], "research.json");
  Object.defineProperty(file, "arrayBuffer", { value: async () => bytes.buffer });
  const digest = createHash("sha256").update(bytes).digest("hex");
  const controller = new AbortController();
  const onProgress = vi.fn();
  const onComplete = vi.fn();
  const requests: { path: string; init: RequestInit }[] = [];
  const send = async <T>(path: string, init: RequestInit) => {
    requests.push({ path, init });
    return reply(path, init) as T;
  };
  const run = () => uploadResearchFile({
    file, path: "/research/history", send, signal: controller.signal,
    settings: { fast_period: 1 }, onProgress, onComplete,
  });
  return { run, digest, controller, requests, onProgress, onComplete };
}

it("keeps settings and file identity across the final short chunk", async () => {
  const upload = transfer(16385, (_, init) => {
    const body = JSON.parse(String(init.body));
    const received = body.offset + body.hex.length / 2;
    return { received, complete: received === body.total };
  });
  await upload.run();
  expect(upload.requests.map(request => request.path)).toEqual(["/research/history/chunk", "/research/history/chunk"]);
  const base = { sha256: upload.digest, total: 16385, fast_period: 1 };
  expect(upload.requests.map(({ init }) => JSON.parse(String(init.body)))).toEqual([
    { ...base, offset: 0, hex: "61".repeat(16384) },
    { ...base, offset: 16384, hex: "61" },
  ]);
  expect(upload.onProgress).toHaveBeenCalledExactlyOnceWith(16384, 16385);
  expect(upload.onComplete).toHaveBeenCalledExactlyOnceWith({ received: 16385, complete: true }, upload.digest);
});

it.each([
  { received: 16383, complete: false },
  { received: 16384, complete: true },
])("stops and cleans up on inconsistent progress %j", async response => {
  const upload = transfer(16385, path => {
    if (path.endsWith("/cancel")) throw new Error("cleanup unavailable");
    return response;
  });
  await expect(upload.run()).rejects.toThrow("invalid history import response");
  expect(upload.requests.map(request => request.path)).toEqual(["/research/history/chunk", "/research/history/cancel"]);
  expect(JSON.parse(String(upload.requests[1].init.body))).toEqual({ sha256: upload.digest });
  expect(upload.onProgress).not.toHaveBeenCalled();
  expect(upload.onComplete).not.toHaveBeenCalled();
});

it("ignores a late acknowledgement and sends cancellation without the aborted signal", async () => {
  const upload = transfer(3, path => {
    if (path.endsWith("/chunk")) upload.controller.abort();
    return { received: 3, complete: true };
  });
  await expect(upload.run()).rejects.toMatchObject({ name: "AbortError" });
  expect(upload.onComplete).not.toHaveBeenCalled();
  expect(upload.requests[1].path).toBe("/research/history/cancel");
  expect(upload.requests[1].init.signal).toBeUndefined();
});

it("does not start an upload after cancellation during file selection", async () => {
  const upload = transfer(3, () => undefined);
  upload.controller.abort();
  await expect(upload.run()).rejects.toMatchObject({ name: "AbortError" });
  expect(upload.requests).toHaveLength(0);
});
