import { expect, it } from "vitest";
import { isSha256, toHex } from "./hex";

it("encodes each byte as two lowercase hex digits", () => {
  expect(toHex(new Uint8Array())).toBe("");
  expect(toHex(Uint8Array.of(0, 1, 10, 15, 16, 254, 255))).toBe("00010a0f10feff");
});

it("requires exactly 32 bytes in lowercase hex without string coercion", () => {
  const digest = "af09".repeat(16);
  expect(isSha256(digest)).toBe(true);
  for (const invalid of [[digest], null, digest.toUpperCase(), digest.slice(1), digest + "0", "z".repeat(64)]) {
    expect(isSha256(invalid)).toBe(false);
  }
});
