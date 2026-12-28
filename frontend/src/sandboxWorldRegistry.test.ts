import { expect, it } from "vitest";
import { parseWorldRegistry } from "./sandboxWorldRegistry";

const instance = "a".repeat(32);
const first = `d-${instance}-one`;
const second = `d-${instance}-two`;
const checksum = "b".repeat(64);
const legacy = { world_id: first, revision: "0", checkpoint_sha256: null };
const verified = { world_id: second, revision: "18446744073709551615", checkpoint_sha256: checksum };
const base = {
  environment: "SANDBOX",
  instance_id: instance,
  worlds: [{ world_id: "main", default: true, durable: true }],
};

it("accepts an older default route without inventing archive checksums", () => {
  const result = parseWorldRegistry({ ...base, archived_worlds: [first] });
  expect(result.worlds[0].world_route_id).toBe("main");
  expect(result.hasChecksumInfo).toBe(false);
  expect(result.archives.get(first)?.metadata).toBeUndefined();
});

it("joins metadata by identity and preserves archive order and exact revisions", () => {
  const result = parseWorldRegistry({
    ...base, archived_worlds: [first, second], archived_world_metadata: [verified, legacy],
  });
  expect([...result.archives.keys()]).toEqual([first, second]);
  expect(result.hasChecksumInfo).toBe(true);
  expect(result.archives.get(first)).toEqual({ legacy: true, metadata: legacy });
  expect(result.archives.get(second)).toEqual({ legacy: false, metadata: verified });
});

it.each([
  { archived_world_metadata: [legacy, legacy] },
  { archived_world_metadata: [legacy, null] },
  { archived_world_metadata: [legacy] },
  { archived_world_metadata: [legacy, { ...verified, revision: "18446744073709551616" }] },
  { archived_world_metadata: [legacy, { ...verified, checkpoint_sha256: "bad" }] },
  { archived_world_metadata: [legacy, verified], legacy_archived_worlds: [] },
  { legacy_archived_worlds: [first, first] },
  { legacy_archived_worlds: [`d-${instance}-other`] },
])("rejects ambiguous or inconsistent archive metadata %#", fields => {
  expect(() => parseWorldRegistry({ ...base, archived_worlds: [first, second], ...fields })).toThrow(/world list/);
});
