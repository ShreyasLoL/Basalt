import { validSandboxAmount } from "./sandboxAmount";
import { validSandboxInstance, validSandboxRoute } from "./sandboxSignals";

type Entry = { world_id: string; world_route_id: string; durable: boolean; default: boolean };
type ArchiveMetadata = { world_id: string; revision: string; checkpoint_sha256: string | null };

const flags = [
  "durable_world_creation_supported",
  "genesis_import_supported",
  "genesis_chunk_import_supported",
  "genesis_transfer_id_supported",
  "scenario_seed_supported",
  "scenario_warmup_supported",
  "archived_checkpoint_export_supported",
  "world_registry_uncertain",
] as const;

export type Registry = Partial<Record<typeof flags[number], boolean>> & {
  environment: "SANDBOX";
  instance_id: string;
  scenario_presets?: string[];
  worlds: Entry[];
  archived_worlds?: string[];
  legacy_archived_worlds?: string[];
  archived_world_metadata?: ArchiveMetadata[];
};

function validDurableId(id: unknown): id is string {
  return typeof id === "string" && id.length <= 128 && /^d-[0-9a-f]{32}-[A-Za-z0-9_-]+$/.test(id);
}

function validEntry(entry: Entry, instance: string) {
  if (!entry || typeof entry.default !== "boolean" || typeof entry.durable !== "boolean" ||
      typeof entry.world_route_id !== "string" || !validSandboxRoute(entry.world_id, entry.world_route_id)) return false;
  // Only the default world can have a legacy name that needs a route alias.
  if (entry.default) return true;
  if (entry.world_id !== entry.world_route_id) return false;
  if (entry.durable) return validDurableId(entry.world_id);
  const prefix = `v-${instance}-`;
  return entry.world_id.startsWith(prefix) && entry.world_id.length > prefix.length;
}

function validArchives(registry: Registry, active: Set<string>) {
  const { archived_worlds: ids, legacy_archived_worlds: legacy, archived_world_metadata: metadata } = registry;
  if (ids !== undefined && (!Array.isArray(ids) || ids.length > 1024 ||
      !ids.every(id => validDurableId(id) && !active.has(id)))) return false;
  const archived = new Set(ids);
  if (ids && archived.size !== ids.length) return false;
  if (legacy !== undefined && (!Array.isArray(legacy) || legacy.length > archived.size ||
      !legacy.every(id => archived.has(id)))) return false;
  const legacyIds = new Set(legacy);
  if (legacy && legacyIds.size !== legacy.length) return false;
  if (metadata === undefined) return true;
  if (!Array.isArray(metadata) || metadata.length !== ids?.length) return false;

  // Deleting from a local copy checks membership and uniqueness together.
  for (const item of metadata) {
    if (!item || !archived.delete(item.world_id) ||
        typeof item.revision !== "string" || !validSandboxAmount(item.revision)) return false;
    const hash = item.checkpoint_sha256;
    if (hash !== null && (typeof hash !== "string" || !/^[0-9a-f]{64}$/.test(hash))) return false;
    if (legacy && legacyIds.has(item.world_id) !== (hash === null)) return false;
  }
  return true;
}

function validRegistry(result: Registry) {
  if (!result || result.environment !== "SANDBOX" || typeof result.instance_id !== "string" ||
      !validSandboxInstance(result.instance_id) ||
      !flags.every(key => result[key] === undefined || typeof result[key] === "boolean")) return false;
  const presets = result.scenario_presets;
  if (presets !== undefined && (!Array.isArray(presets) || presets.length > 20 ||
      !presets.every(name => typeof name === "string" && /^[a-z0-9-]{1,32}$/.test(name)) ||
      new Set(presets).size !== presets.length)) return false;

  const worlds = result.worlds;
  if (!Array.isArray(worlds) || worlds.length > 9 ||
      !worlds.every(entry => validEntry(entry, result.instance_id)) ||
      worlds.filter(entry => entry.default).length !== 1) return false;
  const active = new Set<string>();
  for (const { world_id, world_route_id } of worlds) {
    if (active.has(world_id) || active.has(world_route_id)) return false;
    active.add(world_id);
    active.add(world_route_id);
  }
  return validArchives(result, active);
}

export function parseWorldRegistry(value: unknown): Registry {
  const raw = value as Registry;
  // Older servers omit the default route when the ID is already URL-safe.
  const result = Array.isArray(raw?.worlds) && raw.worlds.length <= 9
    ? { ...raw, worlds: raw.worlds.map(entry => entry?.default && entry.world_route_id === undefined
        ? { ...entry, world_route_id: entry.world_id } : entry) }
    : raw;
  if (!validRegistry(result)) throw new Error("Sandbox world list cannot be displayed safely.");
  return result;
}
