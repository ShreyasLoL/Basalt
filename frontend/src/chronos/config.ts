import { economyLabels, effectLabels, pathLabels, type Command, type Config,
  type Intervention, type Plan, type Production, type StrategyRule } from "./model";

// Chronos transports signed 64-bit, nonnegative clock values as decimal text.
// Check the runtime type first so a number cannot pass via RegExp coercion.
export function isNanoseconds(value: unknown): value is string {
  return typeof value === "string" && /^(0|[1-9]\d{0,18})$/.test(value) &&
    BigInt(value) <= 9_223_372_036_854_775_807n;
}

type Check = (value: unknown) => boolean;
const optional = (check: Check) => (value: unknown) => value === undefined || check(value);
const list = (check: Check) => (value: unknown) => Array.isArray(value) && value.every(check);
const flag = (value: unknown) => typeof value === "boolean";
const unsigned = (value: unknown) => typeof value === "number" && Number.isSafeInteger(value) && value >= 0;
const version = (value: unknown) => value === 1;

function record(value: unknown): value is Record<string, unknown> {
  return !!value && typeof value === "object" && !Array.isArray(value);
}

// Validate the JSON representation before edit() turns it into form text.
// Every field, even an optional one, needs a check when the model changes.
function fields<T>(checks: { [K in keyof T]-?: Check }) {
  const entries: [string, Check][] = Object.entries(checks);
  return (value: unknown): value is T => record(value) &&
    Object.keys(value).every(key => Object.hasOwn(checks, key)) &&
    entries.every(([key, check]) => check(value[key]));
}

const range = fields<{ min: string; max: string }>({ min: isNanoseconds, max: isNanoseconds });
function delays(value: unknown) {
  return record(value) && Object.entries(value).every(([path, delay]) => Object.hasOwn(pathLabels, path) &&
    (isNanoseconds(delay) || range(delay) ||
      (Array.isArray(delay) && delay.length > 0 && delay.length <= 256 && delay.every(isNanoseconds))));
}

const profile = fields<NonNullable<Config["profiles"]>[number]>({ actor: unsigned, paths: delays });
const rule = fields<StrategyRule>({
  actor: unsigned, strategy: unsigned, risk_bps: unsigned, horizon: unsigned,
  sensitivity: unsigned, reports: flag, max_spread: unsigned,
});
const production = fields<Production>({
  firm: unsigned, start: unsigned, periods: unsigned, capacity_bps: unsigned,
  demand_bps: unsigned, overhead_bps: unsigned,
});
const intervention = fields<Intervention>({
  actor: unsigned, after: unsigned, length: unsigned, extra_ns: isNanoseconds,
  effect: value => typeof value === "string" && Object.hasOwn(effectLabels, value),
});

const instruction = { actor: unsigned, order: unsigned, send_ns: isNanoseconds };
const cancel = fields<Omit<Command, "price" | "quantity">>({ ...instruction, action: value => value === "cancel" });
const order = fields<Command>({
  ...instruction, action: value => value === "buy" || value === "sell", price: unsigned, quantity: unsigned,
});

export const isConfig = fields<Config>({
  version, population: optional(unsigned), autonomous: optional(flag), cadence_ns: optional(isNanoseconds),
  scenario: optional(value => typeof value === "string" && Object.hasOwn(economyLabels, value)),
  economy_seed: optional(unsigned), latency_seed: optional(unsigned), tie_seed: optional(unsigned),
  strategy_seed: optional(unsigned), capacity: optional(unsigned), cascade: optional(unsigned),
  service_limit: optional(unsigned), defaults: optional(delays), profiles: optional(list(profile)),
  commands: optional(list(value => cancel(value) || order(value))), windows: optional(list(intervention)),
  production: optional(production), rules: optional(list(rule)),
});

export const isPlan = fields<Plan>({
  schema: version, until_ns: isNanoseconds, config: isConfig,
  max_events: optional(unsigned), trace_limit: optional(unsigned),
});
