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

type RegistryPayload = Partial<Record<typeof flags[number], boolean>> & {
  environment: "SANDBOX";
  instance_id: string;
  scenario_presets?: string[];
  worlds: Entry[];
  archived_worlds?: string[];
  legacy_archived_worlds?: string[];
  archived_world_metadata?: ArchiveMetadata[];
};

type ArchivedWorld = { legacy: boolean; metadata?: ArchiveMetadata };
export type Registry = Omit<RegistryPayload, "archived_worlds" | "legacy_archived_worlds" | "archived_world_metadata"> & {
  archives: ReadonlyMap<string, ArchivedWorld>;
  hasChecksumInfo: boolean;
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

function indexArchives(registry: RegistryPayload, active: Set<string>) {
  const { archived_worlds: ids, legacy_archived_worlds: legacy, archived_world_metadata: metadata } = registry;
  if (ids !== undefined && (!Array.isArray(ids) || ids.length > 1024 ||
      !ids.every(id => validDurableId(id) && !active.has(id)))) return null;
  const archived = new Set(ids);
  if (ids && archived.size !== ids.length) return null;
  if (legacy !== undefined && (!Array.isArray(legacy) || legacy.length > archived.size ||
      !legacy.every(id => archived.has(id)))) return null;
  const legacyIds = new Set(legacy);
  if (legacy && legacyIds.size !== legacy.length) return null;
  // Keep server order even when metadata arrives in a different order.
  const entries = new Map<string, ArchivedWorld>();
  for (const id of archived) entries.set(id, { legacy: legacyIds.has(id) });
  if (metadata === undefined) return entries;
  if (!Array.isArray(metadata) || metadata.length !== ids?.length) return null;
  for (const item of metadata) {
    const entry = entries.get(item?.world_id);
    if (!entry || entry.metadata || typeof item.revision !== "string" || !validSandboxAmount(item.revision)) return null;
    const hash = item.checkpoint_sha256;
    if (hash !== null && (typeof hash !== "string" || !/^[0-9a-f]{64}$/.test(hash))) return null;
    if (legacy && entry.legacy !== (hash === null)) return null;
    entry.legacy = hash === null;
    entry.metadata = item;
  }
  return entries;
}

function readRegistry(result: RegistryPayload): Registry | null {
  if (!result || result.environment !== "SANDBOX" || typeof result.instance_id !== "string" ||
      !validSandboxInstance(result.instance_id) ||
      !flags.every(key => result[key] === undefined || typeof result[key] === "boolean")) return null;
  const presets = result.scenario_presets;
  if (presets !== undefined && (!Array.isArray(presets) || presets.length > 20 ||
      !presets.every(name => typeof name === "string" && /^[a-z0-9-]{1,32}$/.test(name)) ||
      new Set(presets).size !== presets.length)) return null;

  const worlds = result.worlds;
  if (!Array.isArray(worlds) || worlds.length > 9 ||
      !worlds.every(entry => validEntry(entry, result.instance_id)) ||
      worlds.filter(entry => entry.default).length !== 1) return null;
  const active = new Set<string>();
  for (const { world_id, world_route_id } of worlds) {
    if (active.has(world_id) || active.has(world_route_id)) return null;
    active.add(world_id);
    active.add(world_route_id);
  }
  const archives = indexArchives(result, active);
  if (!archives) return null;
  const { archived_worlds, legacy_archived_worlds, archived_world_metadata, ...registry } = result;
  return {
    ...registry, archives,
    hasChecksumInfo: legacy_archived_worlds !== undefined || archived_world_metadata !== undefined,
  };
}

export function parseWorldRegistry(value: unknown): Registry {
  const raw = value as RegistryPayload;
  // Older servers omit the default route when the ID is already URL-safe.
  const result = Array.isArray(raw?.worlds) && raw.worlds.length <= 9
    ? { ...raw, worlds: raw.worlds.map(entry => entry?.default && entry.world_route_id === undefined
        ? { ...entry, world_route_id: entry.world_id } : entry) }
    : raw;
  const registry = readRegistry(result);
  if (!registry) throw new Error("Sandbox world list cannot be displayed safely.");
  return registry;
}
