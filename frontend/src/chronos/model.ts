import { fetchOptional } from "../api";
import { isCheckpoint, sameCheckpoint } from "./checkpoint";

export const pathLabels = {
  public: "Public news", market: "Market data", observe: "Observation", compute: "Computation",
  order: "Order transit", service: "Exchange service", cancel: "Cancel transit", report: "Private report", ack: "Acknowledgement",
};
export type Path = keyof typeof pathLabels;
export type Delays = Partial<Record<Path, string | { min: string; max: string } | string[]>>;
export interface Command {
  actor: number; send_ns: string; order: number; action: "buy" | "sell" | "cancel"; price?: number; quantity?: number;
}
export interface Production {
  firm: number; start: number; periods: number; capacity_bps: number; demand_bps: number; overhead_bps: number;
}
export interface Intervention {
  effect: "halt"|"quotes"|"reports"|"service"|"liquidate"|"withdraw"|"buy_freeze";
  after: number; length: number; actor: number; extra_ns: string;
}
export interface StrategyRule {
  actor:number; strategy:number; risk_bps:number; horizon:number; reports:boolean; sensitivity:number; max_spread:number;
}
export interface Config {
  rules?: StrategyRule[];
  windows?: Intervention[]; production?: Production;
  version: number; population?: number; autonomous?: boolean; scenario?: string;
  defaults?: Delays; profiles?: { actor: number; paths: Delays }[]; commands?: Command[];
  tie_seed?: number; economy_seed?: number; latency_seed?: number; strategy_seed?: number;
  capacity?: number; cascade?: number; service_limit?: number; cadence_ns?: string;
}
export interface Plan {
  schema: number; until_ns: string; trace_limit?: number; max_events?: number; config: Config;
}
export interface Checkpoint {
  schema: 1;
  config: Config; events: number; sha256: string; time_ns: string; history_sha256: string;
  exchange_sha256: string; queue_sha256: string; local_sha256: string; busy: number; tail_ns: string;
}
export interface Trace {
  event: number; parent: number; entity: number; phase: string; time_ns: string; created_ns: string;
  round: number; trades: number; outcome: string; wait_ns: string;
  instruction?: { actor: number; action: string; order: string; price: number; quantity: number; send_ns: string };
  slot?: { arrival_ns: string; start_ns: string; finish_ns: string; ticket: number };
  response?: { order: string; error: string };
  quote?: { market: number; seq: number };
  changes?: { order: string; status: string; cumulative: number }[];
}
export interface Candle { time: string; open: number; high: number; low: number; close: number; volume: number; count: number }
export interface Lookup { by:"order"|"event"|"parent"; id:string; after:number }
type Hit = Pick<Trace,"event"|"parent"|"entity"|"time_ns"|"phase"|"outcome"|"trades"> & { revision:number };
export interface Matches extends Lookup { count:number; hits:Hit[] }
interface Balances { cash: number; assets: number; reserved_assets: number; reserved_cash: number }
export interface Actor extends Balances {
  reports: boolean; sensitivity: number; horizon: number;
  strategy: number; risk: number; opening: number; positions: [number,number,number][];
  id: number; market: number; busy: boolean;
  local: {
    balance: Balances & { as_of_ns: string; revision: number };
    quote: { bid: number | null; ask: number | null; seq: number; last: number | null; published_ns: string };
    news: { period: number; profit: number; dividends: number; failed: boolean } | null;
    gaps: number; stale: number; market_received_ns: string; account_received_ns: string; news_received_ns: string;
  };
}
interface Interval { count: number; min_ns?: string; max_ns?: string; sum_ns?: string | null }
export interface PathPoint { time: string; revision: number; wealth: string; cash: number; known: number; reserved: number }
interface CashPool { opening:number; held:number; reserved:number }
interface Ledger {
  currency:string; issued:number; reservations:number;
  investors:CashPool; household:CashPool; firms:CashPool;
  treasuries:{ company:number; opening:number; held:number }[];
  assets:{ market:number; issued:number; held:number; reserved:number }[];
}
interface Statement {
  company: number; period: number; capacity: number; demand: number; produced: number; sales: number;
  profit: number; dividends: number; cash: number; payable: number; failed: boolean;
}
export interface Result {
  paused?: boolean;
  schema: 1; status: "horizon" | "event_limit"; checkpoint: Checkpoint; summary: Record<string, number>;
  observed: Record<Path | "waiting" | "sent_to_completion" | "quote_age" | "news_age", Interval> &
    { rejection_reasons: Record<string, number> };
  trace: Trace[];
  inspection: {
    lookup?: Matches;
    ledger?: Ledger;
    path?: PathPoint[];
    reports?: Statement[];
    markets: { id: number; name: string; bid: number | null; ask: number | null; last: number | null; trades: number; volume: number;
      sector: string; company: number; candles: Candle[]; reference: number }[];
    actors: Actor[]; next_ns: string | null; working: number;
    orders: { id: string; actor: number; market: number; price: number; remaining: number; side: string }[];
    fills: { id: number; market: number; price: number; quantity: number; buyer: number; seller: number; time_ns: string;
      buy: string; sell: string; revision?: number; aggressor?: "buy"|"sell" }[];
  };
}
export type Request = Omit<Plan, "config"> & ({ config: Config } | { resume: Checkpoint }) & {
  trace_skip?: number; pause_on?: string; track_actor?: number; lookup?: Lookup;
};

export async function execute(request: Request, signal: AbortSignal) {
  const result = await fetchOptional<Result>("/api/v1/research/chronos/run", {
    method: "POST", body: JSON.stringify(request), signal, cache: "no-store",
  });
  if (!result || result.schema !== 1 || !["horizon", "event_limit"].includes(result.status) ||
      !isCheckpoint(result.checkpoint) ||
      !result.observed?.waiting ||
      (result.observed.rejection_reasons !== undefined && (!result.observed.rejection_reasons || typeof result.observed.rejection_reasons !== "object" || Array.isArray(result.observed.rejection_reasons))) ||
      !result.summary || typeof result.summary !== "object" || Array.isArray(result.summary) || !Array.isArray(result.trace) ||
      !Array.isArray(result.inspection?.actors) || !result.inspection.actors.length ||
      !Array.isArray(result.inspection?.markets) || !Array.isArray(result.inspection?.fills) ||
      !Array.isArray(result.inspection?.orders)) {
    throw new Error("Incomplete Chronos response. Reconnect to a current BASALT server and try again.");
  }
  return result;
}

// Rebuild exactly this revision. A trace window, actor path or lookup changes
// the extra data the worker collects, never the state it must reproduce.
type ReplayOptions = Pick<Request, "trace_skip" | "trace_limit" | "track_actor" | "lookup">;
export async function replayCheckpoint(cp: Checkpoint, until: string, options: ReplayOptions, signal: AbortSignal) {
  const result = await execute({ ...options, schema: 1, config: cp.config, until_ns: until, max_events: cp.events }, signal);
  if (!sameCheckpoint(cp, result.checkpoint))
    throw new Error("Trace replay diverged. The displayed result is unchanged.");
  return result;
}
