import { webcrypto } from "node:crypto";
import { afterEach, expect, it, vi } from "vitest";
import { verifyResearchIntegrity } from "./researchIntegrity";

afterEach(() => vi.unstubAllGlobals());

it("checks exact UTF-8 contents and detects modified or malformed digests", async () => {
  vi.stubGlobal("crypto", webcrypto);
  const bundle = { dataset_csv: "abc", dataset_sha256: "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", manifest_json: "", manifest_sha256: "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855" };
  expect(await verifyResearchIntegrity(bundle)).toEqual({ dataset: true, manifest: true });
  expect(await verifyResearchIntegrity({ ...bundle, dataset_csv: "abc\n", manifest_sha256: "invalid" })).toEqual({ dataset: false, manifest: false });
});

it("reports when the browser does not provide SHA-256", async () => {
  vi.stubGlobal("crypto", {});
  await expect(verifyResearchIntegrity({ dataset_csv: "", dataset_sha256: "", manifest_json: "", manifest_sha256: "" })).rejects.toThrow("unavailable");
});
