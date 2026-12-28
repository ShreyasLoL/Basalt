export type ResearchIntegrity = { dataset: boolean; manifest: boolean };

export function isSha256(value: unknown): value is string {
  return typeof value === "string" && /^[0-9a-f]{64}$/.test(value);
}

// Hash the exact UTF-8 strings carried by the export, without parsing or normalizing them.
export async function verifyResearchIntegrity(bundle: { dataset_csv: string; dataset_sha256: string; manifest_json: string; manifest_sha256: string }): Promise<ResearchIntegrity> {
  if (!globalThis.crypto?.subtle) throw new Error("SHA-256 verification is unavailable in this browser.");
  const digest = async (content: string, expected: string) => {
    if (!isSha256(expected)) return false;
    const bytes = new TextEncoder().encode(content);
    const hash = await globalThis.crypto.subtle.digest("SHA-256", bytes);
    const actual = Array.from(new Uint8Array(hash), byte => byte.toString(16).padStart(2, "0")).join("");
    return actual === expected;
  };
  const [dataset, manifest] = await Promise.all([
    digest(bundle.dataset_csv, bundle.dataset_sha256),
    digest(bundle.manifest_json, bundle.manifest_sha256),
  ]);
  return { dataset, manifest };
}
