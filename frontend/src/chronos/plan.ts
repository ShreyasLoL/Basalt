import { runLimits } from "./limits";
import race from "../../../experiments/chronos/race.json";
import operating from "../../../experiments/chronos/operating.json";
import supply from "../../../experiments/chronos/supply.json";
import halted from "../../../experiments/chronos/halt.json";
import { isNanoseconds } from "./config";
import { pathLabels, requiresDelay, type Command, type Config, type Delays, type Path, type Plan } from "./model";

export const paths = Object.keys(pathLabels) as Path[];
export const seeds = ["economy_seed", "tie_seed", "strategy_seed", "latency_seed"] as const;
type Fields = Partial<Record<Path, string>>;
type Settings = Omit<Config, "defaults" | "profiles" | "commands">;
export interface Draft {
  world: Settings; defaults: Fields; profiles: { actor: number; paths: Fields }[]; commands: Command[];
  // The checkpoint hashes the original config, including explicitly empty sections.
  keepEmpty: { defaults:boolean; profiles:boolean; commands:boolean };
  until: string; budget: number; rows: number;
}

export const presets = {
  race: "Liquidity race", operating: "Autonomous economy", slow: "Delayed reports", cancel: "Cancel vs fill",
  halt: "Halted race", supply: "Supply outage", blank: "Custom session",
};
export type Preset = keyof typeof presets;

export function preset(key: Preset): Draft {
  if (key === "supply" || key === "halt") return edit(structuredClone(key === "supply" ? supply : halted) as Plan);
  if (key === "operating") return edit({ ...operating, trace_limit: runLimits.pageRows });
  if (key === "slow") {
    const draft = preset("operating");
    draft.defaults.report = "15000000000";
    return draft;
  }
  if (key === "blank") return edit({ schema: 1, until_ns: "1000", config: { version: 1, autonomous: false, population: 24 } });
  const plan = structuredClone(race) as Plan;
  if (key === "cancel") {
    plan.config.commands![2] = { actor: 1, action: "cancel", send_ns: "100", order: 101 };
    plan.config.defaults!.cancel = "10";
  }
  return edit(plan);
}

function describe(delays: Delays = {}) {
  const fields: Fields = {};
  for (const path of paths) {
    const d = delays[path];
    if (d !== undefined) fields[path] = typeof d === "string" ? d : Array.isArray(d) ? "[" + d.join(", ") + "]" : d.min + ".." + d.max;
  }
  return fields;
}

export function edit(plan: Plan): Draft {
  const { defaults, profiles, commands, ...world } = plan.config;
  return { world, defaults: describe(defaults), commands: commands ?? [],
    keepEmpty: { defaults:defaults !== undefined && !Object.keys(defaults).length,
      profiles:profiles?.length === 0, commands:commands?.length === 0 },
    profiles: (profiles ?? []).map(p => ({ actor: p.actor, paths: describe(p.paths) })),
    until: plan.until_ns, budget: plan.max_events ?? runLimits.events, rows: plan.trace_limit ?? runLimits.pageRows };
}

export function ns(value: string, label: string, positive = false) {
  if (!isNanoseconds(value) || (positive && value === "0"))
    throw new Error(label + " needs whole " + (positive ? "positive " : "") + "nanoseconds without leading zeros.");
  return value;
}

function delays(fields: Fields): Delays {
  const output: Delays = {};
  for (const path of paths) {
    const text = fields[path]?.trim();
    if (!text) continue;
    const name = pathLabels[path];
    if (text.startsWith("[") && text.endsWith("]")) {
      const values = text.slice(1,-1).split(",");
      if (values.length > 256) throw new Error(name + " accepts up to 256 samples.");
      output[path] = values.map(x => ns(x.trim(), name));
    } else if (text.includes("..")) {
      const parts = text.split("..");
      const min = ns(parts[0].trim(), name);
      const max = ns(parts[1].trim(), name);
      if (parts.length !== 2 || BigInt(min) > BigInt(max)) throw new Error(name + " needs an ascending range.");
      output[path] = { min, max };
    } else output[path] = ns(text, name);
  }
  return output;
}

function integer(n: number, name: string, low: number, high: number) {
  if (!Number.isSafeInteger(n) || n < low || n > high)
    throw new Error(name + " must be a whole number from " + low + " to " + high + ".");
  return n;
}

// Reading a recorded page is independent of unfinished edits to the next run.
// A trace-free run (or a cleared field) still needs a usable page size.
export function tracePageSize(rows: number) {
  return Number.isInteger(rows) && rows > 0 && rows <= runLimits.traceRows ? rows : runLimits.pageRows;
}

export function controls(draft: Draft) {
  return { schema: 1, until_ns: ns(draft.until, "Horizon", true),
    max_events: integer(draft.budget, "Event budget", 1, runLimits.events),
    trace_limit: integer(draft.rows, "Trace rows", 0, runLimits.traceRows) };
}

// Simulation::Simulation seeds one operating close, all manual sends and
// exactly one wake per autonomous participant before processing any events.
export function initialEvents({ world, commands }: Draft) {
  const population = world.population ?? 96;
  const wakes = world.autonomous !== false && Number.isInteger(population) && population >= 12 && population <= 256
    ? population : 0;
  return 1 + commands.length + wakes;
}

export function buildPlan(d: Draft): Plan {
  const config: Config = { ...d.world };
  const count = integer(config.population ?? 96, "Population", 12, 256);
  const policies = new Set<number>();
  for (const rule of config.rules ?? []) {
    integer(rule.actor,"Strategy actor",1,count);
    if (policies.has(rule.actor)) throw new Error("Use only one strategy per participant.");
    policies.add(rule.actor);
    integer(rule.strategy,"Strategy",0,7);
    integer(rule.risk_bps,"Risk budget",0,10000);
    integer(rule.horizon,"Report horizon",1,5);
    integer(rule.sensitivity,"Report sensitivity",0,10);
    integer(rule.max_spread,"Maximum spread",0,1000000000000);
  }
  if (config.windows && config.windows.length > 16) throw new Error("Use at most 16 event windows.");
  for (const window of config.windows ?? []) {
    integer(window.actor, "Affected actor", 0, count);
    integer(window.after, "Window start", 0, runLimits.events - 1);
    integer(window.length, "Window length", 1, runLimits.events);
    const delay = requiresDelay(window.effect);
    ns(window.extra_ns, "Additional delay", delay);
    if (!delay && window.extra_ns !== "0") throw new Error("Only transport and service delays take extra time.");
  }
  if (config.production) {
    const p = config.production;
    integer(p.firm,"Company",0,12);
    integer(p.start,"Starting period",1,10000);
    integer(p.periods,"Periods",1,10000);
    integer(p.capacity_bps,"Capacity",0,20000);
    integer(p.demand_bps,"Demand",0,20000);
    integer(p.overhead_bps,"Overhead",0,40000);
    if ([p.capacity_bps,p.demand_bps,p.overhead_bps].every(x => x === 10000))
      throw new Error("Adjust at least one production factor or remove the intervention.");
  }
  ns(config.cadence_ns ?? "1000000000", "Cadence", true);
  for (const seed of seeds) integer(config[seed] ?? 42, seed, 0, Number.MAX_SAFE_INTEGER);
  for (const k of ["capacity", "cascade", "service_limit"] as const)
    integer(config[k] ?? 1, k, 1, k === "cascade" ? 1000000 : 100000);
  const required = initialEvents(d);
  if (config.capacity !== undefined && config.capacity < required)
    throw new Error("Set Pending events to at least " + required + " for the initial schedule.");
  const defaults = delays(d.defaults);
  if (Object.keys(defaults).length || d.keepEmpty.defaults) config.defaults = defaults;
  const actors = new Set<number>();
  if (d.profiles.length || d.keepEmpty.profiles) config.profiles = d.profiles.map(p => {
    const actor = integer(p.actor, "Override actor", 1, count);
    if (actors.has(actor)) throw new Error("Only one latency override per actor is allowed.");
    actors.add(actor);
    return { actor, paths: delays(p.paths) };
  });
  const ids = new Set<number>();
  if (d.commands.length > 256) throw new Error("Desktop sessions allow up to 256 instructions.");
  if (d.commands.length || d.keepEmpty.commands) config.commands = d.commands.map((c, i) => {
    const label = "Instruction " + (i + 1);
    ns(c.send_ns, label + " send time", true);
    integer(c.actor, label + " actor", 1, count);
    integer(c.order, label + " order ID", 1, Number.MAX_SAFE_INTEGER);
    if (c.action === "cancel") return { actor: c.actor, send_ns: c.send_ns, action: c.action, order: c.order };
    if (ids.has(c.order)) throw new Error(label + " repeats an order ID. Give each new order a unique ID.");
    ids.add(c.order);
    integer(c.price ?? 0, label + " price", 1, 1000000000000);
    integer(c.quantity ?? 0, label + " quantity", 1, 1000000000);
    return c;
  });
  const plan = { ...controls(d), config };
  if (JSON.stringify(config).length > 49152) throw new Error("Reduce the configuration to 48 KiB.");
  return plan;
}
