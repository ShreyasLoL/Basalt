import { lazy, Suspense, useCallback, useEffect, useRef, useState, type FormEvent } from "react";
import { ApiError, fetchOptional } from "./api";
import { fetchSandbox, isTransientSandboxReadError } from "./sandboxApi";
import { useSandboxPolling } from "./useSandboxPolling";
import { EmeraldHoldings, ResourceIcon, worldLabel } from "./SandboxResources";
import { PageHeader } from "./WorkspaceUI";
import { SandboxChart, type SandboxBar } from "./SandboxChart";
import { SandboxCompanies, type SandboxCompany, type SandboxSector } from "./SandboxCompanies";
import { validSnapshotNumbers, validMandate, operatingRole, type Operations, type Mandate } from "./operatingData";
import { SandboxEvents, validSandboxEvent, type SandboxEvent } from "./SandboxEvents";
import { MarketQuality, OperatingCompanies, OperatingEvents } from "./OperatingEconomy";
import { SandboxOrderLookup } from "./SandboxOrderLookup";
import { SandboxExecutionHistory } from "./SandboxExecutionHistory";
import { SandboxParticipantHistory } from "./SandboxParticipantHistory";
import { SandboxIndexHistory } from "./SandboxIndexHistory";
import { SandboxSectorHistory } from "./SandboxSectorHistory";
import { matchesSandboxTarget, sandboxTargetPath, useSandboxSelection } from "./SandboxWorldSelection";
import { SANDBOX_CHANGED, SANDBOX_STATUS_CHANGED, SANDBOX_STATUS_UNAVAILABLE, sandboxScope, validSandboxInstance, validSandboxRoute, validPacingGeneration, type SandboxStatusChange } from "./sandboxSignals";
import { validSandboxNanoseconds, type SandboxNanoseconds } from "./sandboxTime";
import { maxSandboxCash, sandboxWireId, validSandboxAmount, validSandboxId, validSandboxOrderId, type SandboxAmount } from "./sandboxAmount";

const SandboxResearch = lazy(() => import("./SandboxResearch")
  .then(module => ({ default: module.SandboxResearch }))
  .catch(() => ({ default: () => <p role="alert">Research tools unavailable. Reconnect to the local server and reload.</p> })));

type IntegrityReport = { world_id: string; revision: number; ledger_ok: boolean; exchange_ok: boolean; storage_uncertain?: boolean };
type Holding = { instrument_id: SandboxAmount; assets: SandboxAmount; reserved_assets: SandboxAmount };
type SectorExposure = { sector: string | null; value_minor: string };
type Account = { sector_exposures?: SectorExposure[] | null; participant_id: SandboxAmount; cash: SandboxAmount; reserved_cash: SandboxAmount; assets: SandboxAmount; reserved_assets: SandboxAmount; additional_assets?: Holding[]; available_cash?: SandboxAmount; asset_value_minor?: string | null; total_value_minor?: string | null; largest_position_instrument_id?: SandboxAmount | null; largest_position_value_minor?: string | null; unpriced_instruments?: SandboxAmount[]; valuation_status?: string; stale_instruments?: SandboxAmount[]; unknown_age_instruments?: SandboxAmount[] };
type Participant = { mandate?: Mandate; participant_id: SandboxAmount; strategy: string; interval_steps: number; phase: number; instrument_id?: SandboxAmount; reference_ticks?: number; inventory_limit?: SandboxAmount };
type Level = { price: number; quantity: number };
type MarketTotals = { execution_count: string | null; volume: string | null; notional_minor: string | null; buyer_fees_minor: string | null };
type Order = { order_id: SandboxAmount; participant_id: SandboxAmount; instrument_id?: SandboxAmount; side: string; price: number; remaining_quantity: number; reserved_cash?: SandboxAmount; autonomous?: boolean };
type Trade = { trade_id: number; buy_order_id?: SandboxAmount; sell_order_id?: SandboxAmount; price: number; quantity: number; virtual_time_ns?: SandboxNanoseconds; buyer_account_id: string; seller_account_id: string; buyer_fee_minor?: string; fee_recipient_participant_id?: string | null };
type Market = { instrument_id: SandboxAmount; asset_symbol: string; tick_size?: number; issued_assets?: SandboxAmount; bids: Level[]; asks: Level[]; working_orders: Order[]; trades: Trade[]; trades_truncated: boolean; bars: SandboxBar[]; bars_truncated: boolean; market_totals?: MarketTotals };
type WorldIndex = { index_id: SandboxAmount; name: string; base_value: string; company_ids: SandboxAmount[]; priced_companies: number; stale_companies?: number; unknown_age_companies?: number; value: string | null; status: string };
type MarketBreadth = { method: string; rising: number; falling: number; unchanged: number; unavailable: number; stale: number; unknown_age: number };
const validBreadth = (breadth: MarketBreadth | undefined) => !!breadth && breadth.method === "LAST_TWO_EXECUTIONS" &&
  ([breadth.rising, breadth.falling, breadth.unchanged, breadth.unavailable, breadth.stale, breadth.unknown_age].every(value => Number.isSafeInteger(value) && value >= 0));
type SandboxSnapshot = { world_id: string; world_route_id?: string; instance_id?: string; pacing_generation?: string; environment: string; revision: number; virtual_time_ns: SandboxNanoseconds; currency: string; currency_decimals?: number; buyer_fee_bps?: number; fee_recipient_participant_id?: string | null; market_totals?: MarketTotals; market_breadth?: MarketBreadth; reverse_execution_history_supported?: boolean; participant_execution_history_supported?: boolean; index_history_supported?: boolean; sector_history_supported?: boolean;
  asset_symbol: string; tick_size?: number; max_order_price?: number; max_order_quantity?: number; book_depth_limit?: number; issued_cash?: SandboxAmount; issued_assets?: SandboxAmount; accepted_order_count?: number; accepted_order_capacity?: number; command_capacity?: number; command_window?: number; journal_entry_count?: number; journal_entry_capacity?: number; operations?: Operations; scenario_name?: string; instrument_id?: SandboxAmount; additional_markets?: Market[]; companies?: SandboxCompany[]; sectors?: SandboxSector[]; indices?: WorldIndex[]; events?: SandboxEvent[]; durable: boolean; checkpoint_compaction_supported?: boolean; checkpoint_export_supported?: boolean; automatic_checkpoint_rollover_supported?: boolean; storage_uncertain?: boolean; autonomous_demo?: boolean; participant_model_version?: number; participants?: Participant[]; clock_mode: "RUNNING" | "PAUSED"; speed: number; pacing_error: string; pacing_error_message?: string; trades_truncated: boolean; bars_truncated: boolean; bars: SandboxBar[]; accounts: Account[]; bids: Level[]; asks: Level[]; working_orders: Order[]; trades: Trade[] };
const activePath = "/api/v1/sandbox/active";
const numberFormat = new Intl.NumberFormat();
const sameId = (a: SandboxAmount | undefined, b: SandboxAmount | undefined) => a !== undefined && b !== undefined && String(a) === String(b);
const positiveInteger = (value: unknown): value is number => typeof value === "number" && Number.isSafeInteger(value) && value > 0;
function exposurePercent(numerator: unknown, denominator: unknown): string {
  const exact = (value: unknown) => typeof value === "string" && /^(0|[1-9]\d{0,19})$/.test(value) && BigInt(value) <= 18446744073709551615n;
  if (!exact(numerator) || !exact(denominator)) return "unavailable";
  const part = BigInt(numerator as string), total = BigInt(denominator as string);
  if (total === 0n || part > total) return "unavailable";
  const hundredths = part * 10000n / total;
  return `${hundredths / 100n}.${(hundredths % 100n).toString().padStart(2, "0")}%`;
}
function totalLabel(value: unknown): string {
  if (value === null) return "exceeds supported range";
  if (typeof value !== "string" || !/^(0|[1-9]\d{0,19})$/.test(value)) return "unavailable";
  const number = BigInt(value);
  return number <= 18446744073709551615n ? numberFormat.format(number) : "unavailable";
}

const emptyOrderDraft = { participant: "1", id: "", price: "", quantity: "", side: "BUY", orderType: "LIMIT" };
const staleSnapshotMessage = "Sandbox connection interrupted. Showing the last confirmed snapshot while retrying.";

type SandboxView = "overview" | "companies" | "exchange" | "ownership" | "events";

export function Sandbox({ view, onOpenExchange, onOpenEvents }: { view: SandboxView; onOpenExchange?: () => void; onOpenEvents?: () => void }) {
  const { target } = useSandboxSelection();
  const [world, setWorld] = useState<SandboxSnapshot | null>(null);
  const path = world ? `/api/v1/sandbox/worlds/${encodeURIComponent(world.world_route_id ?? world.world_id)}` : activePath;
  const downloadScope = world?.instance_id ? `?instance_id=${encodeURIComponent(world.instance_id)}` : "";
  const [error, setError] = useState("");
  const [busy, setBusy] = useState(false);
  const [drafts, setDrafts] = useState<Record<string, typeof emptyOrderDraft>>({});
  const [uncertainOrder, setUncertainOrder] = useState<{ participant: string; order: string } | null>(null);
  const [message, setMessage] = useState("");
  const [compactMessage, setCompactMessage] = useState("");
  const [compactError, setCompactError] = useState(false);
  const [integrity, setIntegrity] = useState<IntegrityReport | null>(null);
  const [integrityError, setIntegrityError] = useState("");
  const [checkingIntegrity, setCheckingIntegrity] = useState(false);
  const [accountPage, setAccountPage] = useState(0);
  const [inspectedParticipant, setInspectedParticipant] = useState<string | null>(null);
  const [selectedInstrument, setSelectedInstrument] = useState("primary");
  const { participant, id, price, quantity, side, orderType } = drafts[selectedInstrument] ?? emptyOrderDraft;
  function editDraft(field: keyof typeof emptyOrderDraft, value: string) {
    setDrafts(previous => ({ ...previous, [selectedInstrument]: {
      ...(previous[selectedInstrument] ?? emptyOrderDraft), [field]: value
    } }));
  }
  const requestSequence = useRef(0);
  const activeWorld = useRef<string | null>(null);
  const lastWorld = useRef<string | null>(null);
  const lastRevision = useRef<SandboxStatusChange | null>(null);
  const commandSequence = useRef(0);
  const busyRef = useRef(false);
  const integritySequence = useRef(0);
  const changeWorld = useCallback((worldId: string | null) => {
    if (activeWorld.current === worldId) return;
    activeWorld.current = worldId;
    ++commandSequence.current; ++integritySequence.current;
    busyRef.current = false;
    setBusy(false); setMessage(""); setCompactMessage(""); setCompactError(false); setCheckingIntegrity(false); setIntegrity(null); setIntegrityError("");
    if (worldId !== null && worldId !== lastWorld.current) {
      setDrafts({}); setUncertainOrder(null);
      setAccountPage(0); setInspectedParticipant(null); setSelectedInstrument("primary");
      lastWorld.current = worldId;
    }
  }, []);
  const refresh = useCallback(async (signal?: AbortSignal) => {
    const sequence = ++requestSequence.current;
    try {
      const result = target
        ? await fetchSandbox<SandboxSnapshot>(sandboxTargetPath(target), target.instanceId, { signal })
        : await fetchOptional<SandboxSnapshot>(activePath, { signal });
      if (signal?.aborted) return;
      if (!matchesSandboxTarget(target, result.world_id, result.world_route_id, result.instance_id)) throw new Error("Sandbox world changed; refresh before continuing.");
      if (result.storage_uncertain !== undefined && typeof result.storage_uncertain !== "boolean") throw new Error("Sandbox data cannot be displayed safely.");
      if (result.checkpoint_compaction_supported !== undefined && typeof result.checkpoint_compaction_supported !== "boolean") throw new Error("Sandbox data cannot be displayed safely.");
      if (result.checkpoint_export_supported !== undefined && typeof result.checkpoint_export_supported !== "boolean") throw new Error("Sandbox data cannot be displayed safely.");
      if (result.automatic_checkpoint_rollover_supported !== undefined && typeof result.automatic_checkpoint_rollover_supported !== "boolean") throw new Error("Sandbox data cannot be displayed safely.");
      if (result.reverse_execution_history_supported !== undefined && typeof result.reverse_execution_history_supported !== "boolean") throw new Error("Sandbox data cannot be displayed safely.");
      if (result.participant_execution_history_supported !== undefined && typeof result.participant_execution_history_supported !== "boolean") throw new Error("Sandbox data cannot be displayed safely.");
      if (result.sector_history_supported !== undefined && typeof result.sector_history_supported !== "boolean") throw new Error("Sandbox data cannot be displayed safely.");
      if (result.command_window !== undefined && (!Number.isSafeInteger(result.command_window) || result.command_window <= 0)) throw new Error("Sandbox data cannot be displayed safely.");
      if ((result.accepted_order_capacity !== undefined && !positiveInteger(result.accepted_order_capacity)) ||
          (result.accepted_order_count !== undefined && result.accepted_order_count !== 0 && !positiveInteger(result.accepted_order_count)) ||
          (result.accepted_order_count !== undefined && result.accepted_order_capacity !== undefined &&
            result.accepted_order_count > result.accepted_order_capacity)) throw new Error("Sandbox order capacity cannot be displayed safely.");
      if (!validSnapshotNumbers(result) || result.environment !== "SANDBOX" || !validSandboxRoute(result.world_id, result.world_route_id) || !validSandboxInstance(result.instance_id) || !validPacingGeneration(result.pacing_generation) || !Number.isSafeInteger(result.revision) || result.revision < 0 || (result.buyer_fee_bps !== undefined && (!Number.isSafeInteger(result.buyer_fee_bps) || result.buyer_fee_bps < 0 || result.buyer_fee_bps > 1000 || (result.buyer_fee_bps > 0 && (typeof result.fee_recipient_participant_id !== "string" || !/^[1-9]\d*$/.test(result.fee_recipient_participant_id))))) || (result.events !== undefined && !Array.isArray(result.events)) || (result.indices !== undefined && !Array.isArray(result.indices)) || (result.sectors !== undefined && !Array.isArray(result.sectors)) || (result.companies !== undefined && !Array.isArray(result.companies)) || (result.additional_markets !== undefined && (!Array.isArray(result.additional_markets) || !result.additional_markets.every(m => m && Array.isArray(m.bids) && Array.isArray(m.asks) && Array.isArray(m.working_orders) && Array.isArray(m.trades) && Array.isArray(m.bars)))) || (result.participants !== undefined && (!Array.isArray(result.participants) || !result.participants.every(p => p && typeof p.strategy === "string"))) || !Array.isArray(result.accounts) || !Array.isArray(result.bids) || !Array.isArray(result.asks) || !Array.isArray(result.working_orders) || !Array.isArray(result.trades) || !Array.isArray(result.bars)) throw new Error("Sandbox data cannot be displayed safely.");
      const validTimes = (market: { bars: SandboxBar[]; trades: Trade[] }) => market.bars.every(bar => bar && validSandboxNanoseconds(bar.start_ns)) && market.trades.every(trade => trade && (trade.virtual_time_ns === undefined || validSandboxNanoseconds(trade.virtual_time_ns)));
      if (!validSandboxNanoseconds(result.virtual_time_ns) || !validTimes(result) || !(result.additional_markets ?? []).every(validTimes)) throw new Error("Sandbox data cannot be displayed safely.");
      if (!(result.sectors ?? []).every(s => s && typeof s.sector === "string" && s.sector.length > 0 &&
          Number.isSafeInteger(s.company_count) && s.company_count > 0 && Number.isSafeInteger(s.priced_companies) &&
          s.priced_companies >= 0 && s.priced_companies <= s.company_count &&
          (s.market_cap_minor == null || validSandboxAmount(s.market_cap_minor)))) throw new Error("Sandbox data cannot be displayed safely.");
      const companies = result.companies ?? [];
      if (result.participants?.some(p => p.mandate !== undefined && !validMandate(p.mandate)))
        throw new Error("Sandbox operating records cannot be displayed safely.");
      if (!companies.every(company => company && validSandboxId(company.instrument_id) &&
          (company.company_id === undefined || validSandboxId(company.company_id)) &&
          typeof company.name === "string" && company.name.length > 0 && typeof company.sector === "string" && company.sector.length > 0 &&
          validSandboxAmount(company.outstanding_shares) && positiveInteger(company.fundamental_reference) &&
          (company.last_trade_price === null || positiveInteger(company.last_trade_price)) &&
          (company.market_cap_minor === null || validSandboxAmount(company.market_cap_minor)) &&
          (company.price_freshness === undefined || typeof company.price_freshness === "string")) ||
          new Set(companies.map(company => String(company.instrument_id))).size !== companies.length)
        throw new Error("Sandbox company data cannot be displayed safely.");
      const events = result.events ?? [];
      if (!events.every(validSandboxEvent) || new Set(events.map(event => String(event.event_id))).size !== events.length)
        throw new Error("Sandbox event data cannot be displayed safely.");
      const validHolding = (holding: Pick<Holding, "assets" | "reserved_assets">) => !!holding && validSandboxAmount(holding.assets) && validSandboxAmount(holding.reserved_assets) && BigInt(holding.reserved_assets) <= BigInt(holding.assets);
      const validAccount = (account: Account) => !!account && validSandboxId(account.participant_id) && validSandboxAmount(account.cash, maxSandboxCash) && validSandboxAmount(account.reserved_cash, maxSandboxCash) &&
        BigInt(account.reserved_cash) <= BigInt(account.cash) && validHolding(account) &&
        (account.available_cash === undefined || (validSandboxAmount(account.available_cash, maxSandboxCash) && BigInt(account.available_cash) === BigInt(account.cash) - BigInt(account.reserved_cash))) &&
        (account.additional_assets === undefined || (Array.isArray(account.additional_assets) && account.additional_assets.every(h => validHolding(h) && validSandboxId(h.instrument_id)))) &&
        ([account.unpriced_instruments, account.stale_instruments, account.unknown_age_instruments].every(ids => ids === undefined || (Array.isArray(ids) && ids.every(validSandboxId)))) &&
        (account.sector_exposures == null || (Array.isArray(account.sector_exposures) && account.sector_exposures.every(row =>
          row && (row.sector === null || (typeof row.sector === "string" && row.sector.length > 0)) &&
          typeof row.value_minor === "string" && validSandboxAmount(row.value_minor)))) &&
        (account.largest_position_instrument_id == null || validSandboxId(account.largest_position_instrument_id));
      if ((result.issued_cash !== undefined && !validSandboxAmount(result.issued_cash, maxSandboxCash)) ||
          (result.issued_assets !== undefined && !validSandboxAmount(result.issued_assets)) || !result.accounts.every(validAccount) ||
          !(result.additional_markets ?? []).every(m => m.issued_assets === undefined || validSandboxAmount(m.issued_assets))) throw new Error("Sandbox data cannot be displayed safely.");
      if (!(result.participants ?? []).every(p => validSandboxId(p.participant_id) && (p.inventory_limit === undefined || (validSandboxAmount(p.inventory_limit) && BigInt(p.inventory_limit) > 0n)))) throw new Error("Sandbox data cannot be displayed safely.");
      if ((result.instrument_id !== undefined && !validSandboxId(result.instrument_id)) ||
          !(result.additional_markets ?? []).every(m => validSandboxId(m.instrument_id)) ||
          !(result.participants ?? []).every(p => p.instrument_id === undefined || validSandboxId(p.instrument_id)) ||
          !(result.indices ?? []).every(i => i && validSandboxId(i.index_id) && Array.isArray(i.company_ids) && i.company_ids.every(validSandboxId))) throw new Error("Sandbox data cannot be displayed safely.");
      const validOrder = (order: Order) => !!order && validSandboxOrderId(order.order_id) && validSandboxId(order.participant_id) && (order.instrument_id === undefined || validSandboxId(order.instrument_id)) && (order.reserved_cash === undefined || validSandboxAmount(order.reserved_cash, maxSandboxCash));
      if (!result.working_orders.every(validOrder) || !(result.additional_markets ?? []).every(m => m.working_orders.every(validOrder))) throw new Error("Sandbox data cannot be displayed safely.");
      const validTradeIds = (market: { trades: Trade[] }) => market.trades.every(t => (t.buy_order_id === undefined || validSandboxOrderId(t.buy_order_id)) && (t.sell_order_id === undefined || validSandboxOrderId(t.sell_order_id)));
      if (!validTradeIds(result) || !(result.additional_markets ?? []).every(validTradeIds)) throw new Error("Sandbox data cannot be displayed safely.");
      if (sequence !== requestSequence.current) return;
      const scope = sandboxScope(result.world_id, result.instance_id);
      if (result.instance_id && lastRevision.current?.scope === scope && (result.revision < lastRevision.current.revision || (lastRevision.current.pacing !== undefined && (result.pacing_generation === undefined || BigInt(result.pacing_generation) < BigInt(lastRevision.current.pacing))))) return;
      lastRevision.current = { scope, revision: result.revision, clock: result.clock_mode,
        pacing: result.pacing_generation ?? (lastRevision.current?.scope === scope ? lastRevision.current.pacing : undefined) };
      changeWorld(scope);
      setWorld(result); setError("");
    } catch (cause) {
      if (signal?.aborted || sequence !== requestSequence.current) return;
      if (isTransientSandboxReadError(cause) && activeWorld.current !== null) {
        setError(staleSnapshotMessage);
      } else {
        changeWorld(null);
        setWorld(null);
        setError(cause instanceof Error ? cause.message : "Sandbox unavailable.");
      }
    }
  }, [changeWorld, target]);
  useEffect(() => { void refresh(); return () => { ++requestSequence.current; ++commandSequence.current; ++integritySequence.current; }; }, [refresh]);
  useEffect(() => {
    const changed = (event: Event) => {
      if (target && event instanceof CustomEvent && event.detail?.instanceMismatch) return;
      void refresh();
    };
    const statusChanged = (event: Event) => {
      if (!(event instanceof CustomEvent)) return;
      const status = event.detail as SandboxStatusChange;
      const current = lastRevision.current;
      if (current?.scope === status.scope && current.revision >= status.revision &&
          current.clock === status.clock && current.pacing === status.pacing) return;
      if (current && current.scope !== status.scope) {
        changeWorld(null);
        setWorld(null);
      }
      void refresh();
    };
    const statusUnavailable = (event: Event) => {
      if (event instanceof CustomEvent && activeWorld.current !== null && event.detail === activeWorld.current) {
        setError(staleSnapshotMessage);
      }
    };
    window.addEventListener(SANDBOX_CHANGED, changed);
    window.addEventListener(SANDBOX_STATUS_CHANGED, statusChanged);
    window.addEventListener(SANDBOX_STATUS_UNAVAILABLE, statusUnavailable);
    return () => {
      window.removeEventListener(SANDBOX_CHANGED, changed);
      window.removeEventListener(SANDBOX_STATUS_CHANGED, statusChanged);
      window.removeEventListener(SANDBOX_STATUS_UNAVAILABLE, statusUnavailable);
    };
  }, [changeWorld, refresh, target]);
  useSandboxPolling(refresh, world !== null && (world.clock_mode === "RUNNING" || !!error));
  async function command<T extends { participant_id: SandboxAmount }>(url: string, body: T, kind: "submit" | "cancel", expectedId: SandboxAmount, expectedQuantity?: number) {
    if (busyRef.current || error || world?.storage_uncertain) return;
    const worldId = activeWorld.current, sequence = ++commandSequence.current;
    const lookupTarget = { participant: String(body.participant_id), order: String(expectedId) };
    busyRef.current = true;
    setBusy(true); setMessage("");
    try {
      const result = await fetchSandbox<{ order_id?: SandboxAmount; status?: string; filled_quantity?: number; remaining_quantity?: number; cancellation_reason?: string | null }>(url, world?.instance_id, { method: "POST", body: JSON.stringify(body) });
      if (sequence !== commandSequence.current || worldId !== activeWorld.current) return;
      window.dispatchEvent(new Event(SANDBOX_CHANGED));
      const filled = result?.filled_quantity, remaining = result?.remaining_quantity;
      const quantitiesValid = kind === "cancel" || (expectedQuantity !== undefined && Number.isSafeInteger(filled) && Number.isSafeInteger(remaining) &&
        filled! >= 0 && remaining! >= 0 && filled! <= expectedQuantity && remaining! <= expectedQuantity &&
        (result?.status === "NEW" ? filled === 0 && remaining === expectedQuantity :
         result?.status === "PARTIALLY_FILLED" ? filled! > 0 && remaining! > 0 && filled! + remaining! === expectedQuantity :
         result?.status === "FILLED" ? filled === expectedQuantity && remaining === 0 :
         result?.status === "CANCELLED" ? filled! < expectedQuantity && remaining === 0 : false));
      if (result && validSandboxOrderId(result.order_id) && String(result.order_id) === String(expectedId) &&
          typeof result.status === "string" && quantitiesValid && (kind === "cancel" ? result.status === "CANCELLED" : ["NEW", "PARTIALLY_FILLED", "FILLED", "CANCELLED"].includes(result.status))) {
        const quantities = kind === "submit" && Number.isSafeInteger(result.filled_quantity) && result.filled_quantity! >= 0 && Number.isSafeInteger(result.remaining_quantity) && result.remaining_quantity! >= 0
          ? ` · Filled ${numberFormat.format(result.filled_quantity!)} · Remaining ${numberFormat.format(result.remaining_quantity!)}` : "";
        const reason = result.cancellation_reason === "SELF_TRADE_PREVENTION" ? " · Remaining quantity cancelled by self-trade prevention" : result.cancellation_reason === "UNFILLED_IMMEDIATE" ? " · Unfilled quantity cancelled immediately" : "";
        setMessage(`Order ${numberFormat.format(BigInt(result.order_id))} · ${result.status.replaceAll("_", " ")}${quantities}${reason}`);
        setUncertainOrder(previous => previous?.participant === lookupTarget.participant && previous.order === lookupTarget.order ? null : previous);
      } else {
        setUncertainOrder(lookupTarget);
        setMessage("Order response could not be verified. Inspect the refreshed world and use order lookup before retrying.");
      }
    } catch (cause) { if (sequence === commandSequence.current && worldId === activeWorld.current) {
      if (!(cause instanceof ApiError) || cause.status < 400 || cause.status === 408 || cause.status >= 500) {
        setUncertainOrder(lookupTarget);
        setMessage(`${kind === "submit" ? "Order" : "Cancellation"} outcome is unknown. Inspect the refreshed world and use order lookup before retrying.`);
        window.dispatchEvent(new Event(SANDBOX_CHANGED));
      } else setMessage(cause.message);
    } }
    finally { if (sequence === commandSequence.current && worldId === activeWorld.current) { busyRef.current = false; setBusy(false); } }
  }
  async function compactCheckpoint() {
    if (busyRef.current || error || !world?.checkpoint_compaction_supported || world.storage_uncertain || world.clock_mode !== "PAUSED") return;
    const worldId = activeWorld.current, sequence = ++commandSequence.current;
    busyRef.current = true;
    setBusy(true); setCompactMessage(""); setCompactError(false);
    try {
      const result = await fetchSandbox<{ compacted?: boolean }>(path + "/checkpoint/compact", world.instance_id, { method: "POST", body: "{}" });
      if (sequence !== commandSequence.current || worldId !== activeWorld.current) return;
      if (result?.compacted !== true) throw new Error("Compaction result could not be confirmed. Refresh the world before retrying.");
      setCompactMessage("Checkpoint compacted. Economic state and revision are unchanged.");
      window.dispatchEvent(new Event(SANDBOX_CHANGED));
    } catch (cause) {
      if (sequence === commandSequence.current && worldId === activeWorld.current) { setCompactError(true); setCompactMessage(cause instanceof Error ? cause.message : "Checkpoint compaction failed."); }
    } finally { if (sequence === commandSequence.current && worldId === activeWorld.current) { busyRef.current = false; setBusy(false); } }
  }
  async function checkIntegrity() {
    const worldId = activeWorld.current, sequence = ++integritySequence.current;
    setCheckingIntegrity(true); setIntegrityError(""); setIntegrity(null);
    try {
      const result = await fetchSandbox<IntegrityReport>(path + "/integrity", world?.instance_id);
      if (sequence !== integritySequence.current || worldId !== activeWorld.current) return;
      if (result.world_id !== world?.world_id || !Number.isSafeInteger(result.revision) || result.revision < 0 || typeof result.ledger_ok !== "boolean" || typeof result.exchange_ok !== "boolean" || (result.storage_uncertain !== undefined && typeof result.storage_uncertain !== "boolean")) throw new Error("Integrity result cannot be displayed safely.");
      setIntegrity(result);
    } catch (cause) { if (sequence === integritySequence.current && worldId === activeWorld.current) setIntegrityError(cause instanceof Error ? cause.message : "Integrity check unavailable."); }
    finally { if (sequence === integritySequence.current && worldId === activeWorld.current) setCheckingIntegrity(false); }
  }
  function submit(event: FormEvent) {
    event.preventDefault();
    if (world?.storage_uncertain) return;
    const values = [price, quantity].map(Number);
    if ([price, quantity].some(value => !/^[1-9]\d*$/.test(value)) || values.some(value => !Number.isSafeInteger(value) || value <= 0) || !validSandboxId(participant) || !validSandboxOrderId(id)) { setMessage("Enter positive whole numbers within the supported range."); return; }
    const selected = world?.additional_markets?.find(m => String(m.instrument_id) === selectedInstrument);
    const tick = selected ? selected.tick_size : world?.tick_size;
    if (tick !== undefined && values[0] % tick !== 0) { setMessage(`Price must be a multiple of ${numberFormat.format(tick)} minor units.`); return; }
    if ((world?.max_order_price !== undefined && values[0] > world.max_order_price) || (world?.max_order_quantity !== undefined && values[1] > world.max_order_quantity)) { setMessage("Price or quantity exceeds the exchange limit."); return; }
    if (operatingRole(world?.operations, participant)) { setMessage("Household and company accounts cannot trade."); return; }
    void command(path + "/orders", { participant_id: sandboxWireId(participant), id: sandboxWireId(id), side, type: orderType, price: values[0], quantity: values[1], ...(selected ? { instrument_id: selected.instrument_id } : {}) }, "submit", id, values[1]);
  }
  const overview = view === "overview";
  const companies = view === "companies";
  const exchange = view === "exchange";
  const ownership = view === "ownership";
  const marketContext = overview || exchange || ownership;
  const selectedMarket = world?.additional_markets?.find(m => String(m.instrument_id) === selectedInstrument);
  const orderCapacity = world?.accepted_order_capacity;
  const remainingOrders = world?.accepted_order_count !== undefined && orderCapacity !== undefined
    ? orderCapacity - world.accepted_order_count : undefined;
  const market = selectedMarket ?? world;
  const exchangeMarket = exchange ? market : undefined;
  const bestBid = exchangeMarket?.bids[0]?.price;
  const bestAsk = exchangeMarket?.asks[0]?.price;
  const opposingQuote = side === "BUY" ? bestAsk : bestBid;
  const bidDepth = exchangeMarket?.bids.reduce((total, level) => total + BigInt(level.quantity), 0n) ?? 0n;
  const askDepth = exchangeMarket?.asks.reduce((total, level) => total + BigInt(level.quantity), 0n) ?? 0n;
  const totalDepth = bidDepth + askDepth;
  // Signed bid-minus-ask imbalance in tenths of a percent, rounded toward zero.
  const imbalanceTenths = totalDepth > 0n ? ((bidDepth - askDepth) * 1000n / totalDepth) : null;
  const imbalance = imbalanceTenths === null ? "unavailable" : `${imbalanceTenths < 0n ? "−" : imbalanceTenths > 0n ? "+" : ""}${numberFormat.format((imbalanceTenths < 0n ? -imbalanceTenths : imbalanceTenths) / 10n)}.${(imbalanceTenths < 0n ? -imbalanceTenths : imbalanceTenths) % 10n}%`;
  const latestTrade = exchangeMarket?.trades.at(-1);
  let retainedVolume = 0n;
  let retainedNotional = 0n;
  for (const trade of exchangeMarket?.trades ?? []) {
    const tradedUnits = BigInt(trade.quantity);
    retainedVolume += tradedUnits;
    retainedNotional += BigInt(trade.price) * tradedUnits;
  }
  const selectedCompany = marketContext ? world?.companies?.find(c => sameId(c.instrument_id, market?.instrument_id)) : undefined;
  const companiesByInstrument = new Map(world?.companies?.map(company => [String(company.instrument_id), company]));
  const selectedSector = selectedCompany ? world?.sectors?.find(s => s.sector === selectedCompany.sector) : undefined;
  // Sum exact integer ownership from this single revision; never infer an absent holding as zero.
  const supplyAccounts = overview || ownership ? world?.accounts : undefined;
  const cashOwned = supplyAccounts?.reduce((total, account) => total + BigInt(account.cash), 0n);
  const selectedSupply = selectedMarket ? selectedMarket.issued_assets : world?.issued_assets;
  const positions = supplyAccounts?.map(account => selectedMarket
    ? account.additional_assets?.find(holding => sameId(holding.instrument_id, selectedMarket.instrument_id))?.assets
    : account.assets);
  const assetsOwned = positions?.every(position => position !== undefined)
    ? positions.reduce<bigint>((total, position) => total + BigInt(position!), 0n) : undefined;
  const cashConserved = world?.issued_cash !== undefined && cashOwned !== undefined ? cashOwned === BigInt(world.issued_cash) : undefined;
  const assetsConserved = selectedSupply !== undefined && assetsOwned !== undefined ? assetsOwned === BigInt(selectedSupply) : undefined;
  const ticketAccount = exchange ? world?.accounts.find(account => String(account.participant_id) === participant) : undefined;
  const ticketHolding = selectedMarket ? ticketAccount?.additional_assets?.find(holding => sameId(holding.instrument_id, selectedMarket.instrument_id)) : undefined;
  const availableCash = ticketAccount ? (ticketAccount.available_cash === undefined ? BigInt(ticketAccount.cash) - BigInt(ticketAccount.reserved_cash) : BigInt(ticketAccount.available_cash)) : undefined;
  const availableAssets = ticketAccount ? (selectedMarket ? (ticketHolding ? BigInt(ticketHolding.assets) - BigInt(ticketHolding.reserved_assets) : undefined) : BigInt(ticketAccount.assets) - BigInt(ticketAccount.reserved_assets)) : undefined;
  const ticketNumbers = [price, quantity].map(value => exchange && /^[1-9]\d*$/.test(value) && Number.isSafeInteger(Number(value)) ? BigInt(value) : null);
  const feeBps = BigInt(world?.buyer_fee_bps ?? 0);
  const [unitPrice, units] = ticketNumbers;
  const unitBound = unitPrice === null ? null : unitPrice + (side === "BUY" ? (unitPrice * feeBps + 9999n) / 10000n : 0n);
  const orderBound = unitBound !== null && units !== null ? unitBound * units : null;
  const resourceLimit = side === "SELL" ? availableAssets : availableCash !== undefined && unitBound !== null ? availableCash / unitBound : undefined;
  let maximumUnits: bigint | undefined;
  if (resourceLimit !== undefined && unitPrice !== null && positiveInteger(market?.tick_size) &&
      unitPrice % BigInt(market.tick_size) === 0n && positiveInteger(world?.max_order_price) && unitPrice <= BigInt(world.max_order_price) &&
      positiveInteger(world.max_order_quantity)) {
    const exchangeLimit = BigInt(world.max_order_quantity);
    maximumUnits = resourceLimit < exchangeLimit ? resourceLimit : exchangeLimit;
  }
  const cashShortfall = side === "BUY" && orderBound !== null && availableCash !== undefined && orderBound > BigInt(availableCash) ? orderBound - BigInt(availableCash) : null;
  const assetShortfall = side === "SELL" && units !== null && availableAssets !== undefined && units > availableAssets ? units - availableAssets : null;
  const inspectedAccount = ownership && inspectedParticipant !== null ? world?.accounts.find(account => String(account.participant_id) === inspectedParticipant) : undefined;
  const inspectedConfig = inspectedAccount ? world?.participants?.find(item => String(item.participant_id) === inspectedParticipant) : undefined;
  const researchMarkets = world && inspectedAccount ? [world, ...(world.additional_markets ?? [])] : [];
  const researchOrders = researchMarkets.flatMap(item => item.working_orders.filter(order => String(order.participant_id) === inspectedParticipant).map(order => ({ ...order, symbol: item.asset_symbol })));
  const researchTrades = researchMarkets.flatMap(item => item.trades.filter(trade => trade.buyer_account_id === String(inspectedParticipant) || trade.seller_account_id === String(inspectedParticipant)).map(trade => ({ ...trade, symbol: item.asset_symbol })));
  const inventoryRisk = (() => {
    if (!world || !inspectedAccount || !inspectedConfig || inspectedConfig.inventory_limit === undefined || !Number.isSafeInteger(world.participant_model_version)) return null;
    const instrument = inspectedConfig.instrument_id ?? world.instrument_id;
    if (!validSandboxId(instrument)) return null;
    const market = researchMarkets.find(item => sameId(item.instrument_id, instrument));
    const owned = sameId(instrument, world.instrument_id) ? inspectedAccount.assets : inspectedAccount.additional_assets?.find(item => sameId(item.instrument_id, instrument))?.assets;
    if (!market || owned === undefined) return null;
    const countsPending = world.participant_model_version! >= 10;
    const ownBuys = market.working_orders.filter(order => String(order.participant_id) === inspectedParticipant && order.side === "BUY");
    if (countsPending && ownBuys.some(order => typeof order.autonomous !== "boolean" || !Number.isSafeInteger(order.remaining_quantity) || order.remaining_quantity < 0)) return null;
    const limit = BigInt(inspectedConfig.inventory_limit), held = BigInt(owned);
    let room = held >= limit ? 0n : limit - held;
    const before = room;
    if (countsPending) for (const order of ownBuys) if (!order.autonomous) room -= room < BigInt(order.remaining_quantity) ? room : BigInt(order.remaining_quantity);
    return { symbol: market.asset_symbol, counted: before - room, room, countsPending };
  })();
  function holdingMark(instrumentId: SandboxAmount | undefined, lastTrade: number | undefined, owned: SandboxAmount | undefined) {
    if (owned === undefined) return { price: "Unavailable", value: "Unavailable", freshness: "Unavailable" };
    const company = world?.companies?.find(item => sameId(item.instrument_id, instrumentId));
    const price = company?.last_trade_price ?? lastTrade;
    if (price === undefined || price === null) return { price: "No trade", value: BigInt(owned) === 0n ? "0" : "Unavailable", freshness: "No trade" };
    return { price: numberFormat.format(price), value: (BigInt(owned) * BigInt(price)).toString(), freshness: company?.price_freshness?.toLowerCase().replaceAll("_", " ") ?? "Unavailable" };
  }
  function instrumentNames(ids: SandboxAmount[] | undefined): string {
    if (!Array.isArray(ids)) return "Unavailable";
    if (ids.length === 0) return "None";
    return ids.map(id => sameId(id, world?.instrument_id) ? world!.asset_symbol : world?.additional_markets?.find(item => sameId(item.instrument_id, id))?.asset_symbol ?? `Instrument ${id}`).join(", ");
  }
  const pageCount = Math.max(1, Math.ceil((world?.accounts.length ?? 0) / 20));
  const visiblePage = Math.min(accountPage, pageCount - 1);
  const listedMarkets = world?.instrument_id === undefined ? world?.additional_markets ?? [] : [
    { instrument_id: world.instrument_id, asset_symbol: world.asset_symbol }, ...(world.additional_markets ?? []),
  ];
  const emeralds = world?.currency === "EMERALD" && world.currency_decimals === 0;
  const manual = overview && emeralds && world.asset_symbol === "DIAMOND"
    ? world.accounts.find(a => sameId(a.participant_id, 1)) : undefined;
  const netheriteId = manual && world?.additional_markets?.find(m => m.asset_symbol === "NETHERITE")?.instrument_id;
  const netherite = manual?.additional_assets?.find(a => sameId(a.instrument_id, netheriteId));
  const unit = emeralds ? "Emeralds" : `${world?.currency} minor units`;
  const primaryIndex = world?.indices?.[0];
  const breadth = world?.market_breadth && validBreadth(world.market_breadth) &&
    (world.market_breadth.rising || world.market_breadth.falling || world.market_breadth.unchanged || world.market_breadth.unavailable)
    ? world.market_breadth : null;
  const heading = {
    overview: ["Economy Sandbox", world?.autonomous_demo && world.revision === 0 && world.clock_mode === "PAUSED"
      ? "Press Play to start trading, or advance one second at a time."
      : "Select a market to see its order book and place a simulated trade."],
    companies: ["Sandbox Companies", "Inspect registered companies, execution prices, and sector capitalization."],
    exchange: ["Sandbox Exchange", "Choose a market and place an order using a participant’s available balance."],
    ownership: ["Sandbox Ownership", "Inspect participant balances, reservations, valuations, and trading activity."],
    events: ["Sandbox Events", "Inspect scenario events and their status at the confirmed world revision."],
  }[view];
  return <>
    <PageHeader title={heading[0]} subtitle={heading[1]} action={<button className="subtle-button" aria-label="Refresh Sandbox" onClick={() => void refresh()}>Refresh</button>} />
    {error && <div role="alert" className="connection-banner">{error} <button className="text-button" onClick={() => void refresh()}>Retry</button></div>}
    {!world && !error && <p role="status">Loading Sandbox world…</p>}
    {message && <p role="status" className="connection-banner">{message}</p>}
    {world && market && <div className={`sandbox-workstation sandbox-view-${view}`}>
      <section className="sandbox-overview">
        <h2 title={world.world_id}>{worldLabel(world.world_id)}{marketContext && ` · ${market.asset_symbol}`}</h2>
        {marketContext && !!world.additional_markets?.length && <label>Market
          <select value={selectedMarket ? selectedInstrument : "primary"} onChange={event => setSelectedInstrument(event.target.value)}>
            <option value="primary">{world.asset_symbol}</option>
            {world.additional_markets.map(item => <option key={item.instrument_id} value={item.instrument_id}>{item.asset_symbol}</option>)}
          </select>
        </label>}
        <span className="sandbox-unit"><ResourceIcon symbol={world.currency} />{unit}</span>
        <span>{world.durable ? "Checkpoint-backed" : "Volatile · resets on restart"}</span>
        <a href={`${path}/genesis.json${downloadScope}`} download aria-label="Download initial genesis configuration" title="Initial allocations and configuration only">Download genesis</a>
        <details className="sandbox-snapshot">
          <summary>Snapshot details</summary>
          <p>Scenario {world.scenario_name ?? "normal"} · Revision {numberFormat.format(world.revision)} · Virtual time {numberFormat.format(BigInt(world.virtual_time_ns))} ns</p>
          {marketContext && selectedCompany && <p>{selectedCompany.name} · {selectedCompany.sector} · Shares {selectedCompany.outstanding_shares} · Fundamental reference {numberFormat.format(selectedCompany.fundamental_reference)} · Last trade {selectedCompany.last_trade_price === null ? "unavailable" : numberFormat.format(selectedCompany.last_trade_price)} · Price freshness {selectedCompany.price_freshness?.toLowerCase() ?? "unavailable"} · Market capitalization {selectedCompany.market_cap_minor === null ? (selectedCompany.market_cap_status === "OVERFLOW" ? "exceeds supported range" : "unavailable until first trade") : `${selectedCompany.market_cap_minor} ${unit}`}</p>}
          {marketContext && selectedSector && <p>{selectedSector.sector} sector · {selectedSector.priced_companies} of {selectedSector.company_count} companies have traded · Stale marks {selectedSector.stale_companies ?? "unavailable"} · Unknown mark ages {selectedSector.unknown_age_companies ?? "unavailable"} · Total capitalization {selectedSector.market_cap_minor === null ? (selectedSector.market_cap_status === "OVERFLOW" ? "exceeds supported range" : "unavailable until all constituents trade") : `${selectedSector.market_cap_minor} ${unit}`}</p>}
          <p>Prices and cash use {unit}. Clock: {world.clock_mode === "RUNNING" ? `running · target ${world.speed}×` : "paused"}; each step advances one second{world.autonomous_demo ? (world.participant_model_version && world.participant_model_version >= 8 ? " and runs scheduled participants" : ` and runs participants in ${world.asset_symbol}`) : ""}.</p>
        </details>
        {world.storage_uncertain && <p role="alert">Checkpoint durability could not be confirmed. Reopen the Sandbox before submitting orders or advancing the world.</p>}
        {world.pacing_error && <p role="alert">Automatic pacing stopped: {world.pacing_error_message || world.pacing_error}</p>}
        {remainingOrders !== undefined && orderCapacity !== undefined && remainingOrders <= orderCapacity / 10 &&
          <p role={remainingOrders === 0 ? "alert" : "status"}>{remainingOrders === 0 ?
            "Order history is full. New orders are unavailable in this world. You can still look up accepted orders." :
            `Order history has room for ${numberFormat.format(remainingOrders)} more ${remainingOrders === 1 ? "order" : "orders"}.`}
            {" "}Worlds retain accepted order receipts across journal compaction. Create a separate world for fresh order history.</p>}
        {((world.command_capacity && world.command_capacity - world.revision <= (world.command_window ?? world.command_capacity) / 10) ||
          (world.journal_entry_capacity && world.journal_entry_count !== undefined && world.journal_entry_count >= world.journal_entry_capacity * 0.9)) ?
          <p role="status">{world.automatic_checkpoint_rollover_supported ?
            "Journal windows roll over automatically up to the absolute revision limit." :
            world.checkpoint_compaction_supported ? "The command journal is nearing its limit. Pause and compact the checkpoint to renew the window." :
            "The command journal is nearing its limit."}
            {world.command_capacity !== undefined && ` Revisions used ${numberFormat.format(world.revision)} / ${numberFormat.format(world.command_capacity)}.`}
            {world.journal_entry_capacity !== undefined && world.journal_entry_count !== undefined &&
              ` Journal entries used ${numberFormat.format(world.journal_entry_count)} / ${numberFormat.format(world.journal_entry_capacity)}.`}</p> : null}
      </section>
      {companies && world.operations && <OperatingCompanies key={"operations-" + sandboxScope(world.world_id, world.instance_id)}
        data={world.operations} companies={world.companies ?? []} revision={world.revision} currency={world.currency} />}
      {manual && netherite && <EmeraldHoldings cash={manual.cash} diamonds={manual.assets} netherite={netherite.assets} />}
      {overview && world.operations && <MarketQuality data={world.operations} revision={world.revision} />}
      {companies && <SandboxCompanies key={sandboxScope(world.world_id, world.instance_id)}
        companies={world.companies ?? []} sectors={world.sectors ?? []} instrument={market.instrument_id}
        markets={listedMarkets} currency={world.currency} revision={world.revision} onOpenExchange={onOpenExchange && (id => {
          setSelectedInstrument(sameId(id, world.instrument_id) ? "primary" : String(id));
          onOpenExchange();
        })} />}
      {view === "events" && world.operations && <OperatingEvents data={world.operations}
        companies={world.companies ?? []} revision={world.revision} currency={world.currency} />}
      {view === "events" && !world.operations && <SandboxEvents key={sandboxScope(world.world_id, world.instance_id)}
        events={world.events ?? []} markets={listedMarkets} revision={world.revision} />}
      {exchange && <>
        <div className="sandbox-exchange-layout">
          <div className="sandbox-chart"><SandboxChart bars={market.bars} truncated={market.bars_truncated} currency={world.currency} unit={unit} marketScope={`${sandboxScope(world.world_id, world.instance_id)}:${selectedInstrument}`} virtualTimeNs={world.virtual_time_ns} />
            <details className="sandbox-export"><summary>Export price history</summary><p>Research export contains finalized one-minute Sandbox candles with virtual timestamps shifted by 2 ns for research compatibility. Prices use 10,000 research units per {world.currency}; precision must be exact.{market.bars_truncated ? " Older candles are unavailable." : ""}</p>
            {(selectedMarket?.instrument_id ?? world.instrument_id) && market.bars.some(bar => BigInt(bar.start_ns) / 60_000_000_000n < BigInt(world.virtual_time_ns) / 60_000_000_000n) ? <><a href={`${path}/markets/${selectedMarket?.instrument_id ?? world.instrument_id}/history.csv${downloadScope}`} download>Download Sandbox history CSV</a>{" · "}<a href={`${path}/markets/${selectedMarket?.instrument_id ?? world.instrument_id}/history.json${downloadScope}`} download>Download history with provenance</a></> : <span>No finalized candles available to export.</span>}</details></div>

          <section className="panel sandbox-order-entry"><h2>Order entry <ResourceIcon symbol={market.asset_symbol} />{market.asset_symbol}</h2><form className="ticket-form sandbox-ticket" onSubmit={submit}>
              <label>Participant ID<input inputMode="numeric" value={participant} onChange={e => editDraft("participant", e.target.value)} required /></label>
              <label>Order ID<input inputMode="numeric" value={id} onChange={e => editDraft("id", e.target.value)} required /></label>
              <label>Side<select value={side} onChange={e => editDraft("side", e.target.value)}><option>BUY</option><option>SELL</option></select></label>
              <label>Order type<select value={orderType} onChange={e => editDraft("orderType", e.target.value)}><option value="LIMIT">Limit</option><option value="MARKET">Protected market</option></select></label>
              <label>{orderType === "MARKET" ? (side === "BUY" ? "Maximum buy price" : "Minimum sell price") : "Price"} in {unit}<input inputMode="numeric" value={price} onChange={e => editDraft("price", e.target.value)} required /></label>
              <label>Quantity<input inputMode="numeric" value={quantity} onChange={e => editDraft("quantity", e.target.value)} required /></label>
              {positiveInteger(opposingQuote) && <button type="button" className="subtle-button" disabled={busy || world.storage_uncertain}
                onClick={() => editDraft("price", String(opposingQuote))}>Use {market.asset_symbol} best {side === "BUY" ? "ask" : "bid"} ({numberFormat.format(opposingQuote)})</button>}
              {maximumUnits !== undefined && <button type="button" className="subtle-button" disabled={busy || world.storage_uncertain || maximumUnits === 0n}
                onClick={() => editDraft("quantity", String(maximumUnits))}>Use maximum quantity ({numberFormat.format(maximumUnits)})</button>}
              <button className="primary-button" disabled={busy || !!error || world.storage_uncertain}>Submit {orderType === "MARKET" ? "protected market" : "limit"} order</button>
            </form><div className="sandbox-ticket-context" aria-live="polite">
              {orderType === "MARKET" && <span>Executes immediately only at the protection price or better; any unfilled quantity is cancelled. Buy orders reserve the maximum price and applicable fees for the full quantity.</span>}
              <span>Available cash: {availableCash === undefined ? "unavailable" : `${numberFormat.format(availableCash)} ${unit}`}</span>
              <span>Available {market.asset_symbol}: {availableAssets === undefined ? "unavailable" : numberFormat.format(availableAssets)}</span>
              {orderBound !== null && <span>{side === "BUY" ? (orderType === "MARKET" ? "Maximum protected expenditure" : "Maximum limit expenditure") : (orderType === "MARKET" ? "Full quantity at protection price" : "Limit value")}: {numberFormat.format(orderBound)} {unit}</span>}
              <span>Price increment: {market.tick_size === undefined ? "unavailable" : `${numberFormat.format(market.tick_size)} ${emeralds && market.tick_size === 1 ? "Emerald" : unit}`} · Maximum price: {world.max_order_price === undefined ? "unavailable" : numberFormat.format(world.max_order_price)} · Maximum quantity: {world.max_order_quantity === undefined ? "unavailable" : numberFormat.format(world.max_order_quantity)}</span>
              {cashShortfall !== null && <span>At revision {numberFormat.format(world.revision)}, this {orderType === "MARKET" ? "protected market" : "limit"} order exceeds available cash by {numberFormat.format(cashShortfall)} {unit}.</span>}
              {assetShortfall !== null && <span>At revision {numberFormat.format(world.revision)}, this order exceeds available {market.asset_symbol} by {numberFormat.format(assetShortfall)} {assetShortfall === 1n ? "unit" : "units"}.</span>}
              <span>Balances reflect the last snapshot; the exchange validates reservations when an order is submitted. {feeBps === 0n ? "Sandbox exchange fees are zero." : `Buyers pay ${feeBps} basis points per execution, rounded up to a minor unit, to participant ${world.fee_recipient_participant_id}. The reservation covers the rounded fee per unit.`}</span>
            </div></section>
          <section className="panel sandbox-book"><h2>Order book</h2><p>Best bid: {bestBid ?? "—"} · Best ask: {bestAsk ?? "—"} · Spread: {bestBid !== undefined && bestAsk !== undefined ? numberFormat.format(bestAsk - bestBid) : "unavailable"}</p><p>Last execution: {latestTrade ? numberFormat.format(latestTrade.price) : "unavailable"} · Retained execution volume: {numberFormat.format(retainedVolume)} · Retained notional: {numberFormat.format(retainedNotional)} {unit}</p><p>Volume and notional sum the retained executions for this market{market.trades_truncated ? "; earlier executions are excluded" : ""}.</p>
              <p>Since genesis: executions {totalLabel(market.market_totals?.execution_count)} · Volume {totalLabel(market.market_totals?.volume)} · Notional {totalLabel(market.market_totals?.notional_minor)} {unit} · Buyer fees assessed {totalLabel(market.market_totals?.buyer_fees_minor)} {unit}. Totals include executions outside the retained history.</p>
              <h3>Price levels</h3><p>Displayed-depth imbalance: {imbalance} (bid quantity minus ask quantity, divided by total displayed quantity).</p><p>Aggregated quantity at each price{world.book_depth_limit === undefined ? "; depth limit unavailable" : ` · up to ${numberFormat.format(world.book_depth_limit)} levels per side`}.</p>
              <div className="sandbox-depth"><div><h4>Bids</h4>{market.bids.length === 0 ? <p>No bids.</p> : <div className="table-scroll" role="region" aria-label="Bid depth" tabIndex={0}><table><thead><tr><th>Price</th><th>Quantity</th></tr></thead><tbody>{market.bids.map(level => <tr key={level.price}><td>{numberFormat.format(level.price)}</td><td>{numberFormat.format(level.quantity)}</td></tr>)}</tbody></table></div>}</div>
              <div><h4>Asks</h4>{market.asks.length === 0 ? <p>No asks.</p> : <div className="table-scroll" role="region" aria-label="Ask depth" tabIndex={0}><table><thead><tr><th>Price</th><th>Quantity</th></tr></thead><tbody>{market.asks.map(level => <tr key={level.price}><td>{numberFormat.format(level.price)}</td><td>{numberFormat.format(level.quantity)}</td></tr>)}</tbody></table></div>}</div></div>
              <h3>Working orders</h3>{market.working_orders.length === 0 ? <p>No working orders.</p> : <div className="table-scroll" tabIndex={0} role="region" aria-label="Sandbox working orders"><table><thead><tr><th>ID</th><th>Owner</th><th>Side</th><th>Price</th><th>Remaining</th><th>Action</th></tr></thead><tbody>{market.working_orders.map(order => <tr key={order.order_id}><td>{order.order_id}</td><td>{order.participant_id}</td><td>{order.side}</td><td>{order.price}</td><td>{order.remaining_quantity}</td><td><button disabled={busy || !!error || world.storage_uncertain} onClick={() => void command(path + "/orders/" + order.order_id + "/cancel", { participant_id: order.participant_id }, "cancel", order.order_id)}>Cancel</button></td></tr>)}</tbody></table></div>}</section>

        </div>
        <section className="panel sandbox-executions"><h2>Committed executions</h2>{(market.trades_truncated || market.trades.length > 100) && <p>Showing the latest {Math.min(100, market.trades.length)} retained executions; older executions are not shown.</p>}{market.trades.length === 0 ? <p>No executions yet. Crossing participant orders create trades.</p> : <div className="table-scroll" tabIndex={0} role="region" aria-label="Sandbox executions"><table><thead><tr><th>Trade</th><th>Buyer</th><th>Seller</th><th>Price</th><th>Quantity</th><th>Buyer fee ({emeralds ? "Emeralds" : "minor units"})</th><th>Fee recipient</th></tr></thead><tbody>{market.trades.slice(-100).reverse().map(trade => <tr key={trade.trade_id}><td>{trade.trade_id}</td><td>{trade.buyer_account_id}</td><td>{trade.seller_account_id}</td><td>{trade.price}</td><td>{trade.quantity}</td><td>{typeof trade.buyer_fee_minor === "string" && /^\d+$/.test(trade.buyer_fee_minor) ? numberFormat.format(BigInt(trade.buyer_fee_minor)) : "Unavailable"}</td><td>{typeof trade.fee_recipient_participant_id === "string" && /^[1-9]\d*$/.test(trade.fee_recipient_participant_id) ? trade.fee_recipient_participant_id : trade.fee_recipient_participant_id === null ? "None" : "Unavailable"}</td></tr>)}</tbody></table></div>}</section>
        <SandboxExecutionHistory key={`${sandboxScope(world.world_id, world.instance_id)}:${selectedMarket?.instrument_id ?? world.instrument_id}:${world.reverse_execution_history_supported === true}`} worldId={world.world_id} routeId={world.world_route_id} instanceId={world.instance_id} instrumentId={selectedMarket?.instrument_id ?? world.instrument_id} symbol={market.asset_symbol} currency={world.currency} unit={unit} reverse={world.reverse_execution_history_supported === true} />
        <SandboxOrderLookup uncertainOrder={uncertainOrder} key={`order-receipt:${sandboxScope(world.world_id, world.instance_id)}`} worldId={world.world_id} routeId={world.world_route_id} instanceId={world.instance_id} currency={world.currency} unit={unit} revision={world.revision} storageUncertain={world.storage_uncertain} workingOrders={[...world.working_orders, ...(world.additional_markets ?? []).flatMap(item => item.working_orders)]} markets={[{ instrument_id: world.instrument_id, trades: world.trades, trades_truncated: world.trades_truncated }, ...(world.additional_markets ?? [])]} />
      </>}
      {overview && <>
        {(primaryIndex || breadth) && <div className="sandbox-economy-pulse">
          {primaryIndex && <section className="panel sandbox-index-lead" aria-labelledby="sandbox-primary-index">
            <h2 id="sandbox-primary-index">{primaryIndex.name}</h2>
            <p className="sandbox-index-level">
              {validSandboxAmount(primaryIndex.value) ? numberFormat.format(BigInt(primaryIndex.value)) : primaryIndex.status === "OVERFLOW" ? "Overflow" : "Unavailable"}
            </p>
            <dl className="sandbox-index-facts">
              <div><dt>Base level</dt><dd>{validSandboxAmount(primaryIndex.base_value) ? numberFormat.format(BigInt(primaryIndex.base_value)) : primaryIndex.base_value}</dd></div>
              <div><dt>Constituents priced</dt><dd>{numberFormat.format(primaryIndex.priced_companies)} / {numberFormat.format(primaryIndex.company_ids.length)}</dd></div>
              <div><dt>Stale prices</dt><dd>{primaryIndex.stale_companies ?? "Unavailable"}</dd></div>
            </dl>
          </section>}
          {breadth && <section className="panel sandbox-breadth" aria-labelledby="sandbox-breadth-title">
            <h2 id="sandbox-breadth-title">Market breadth</h2>
            <div className="breadth-bar" aria-hidden="true">
              {[breadth.rising, breadth.falling, breadth.unchanged, breadth.unavailable].map((count, index) =>
                <span key={index} style={{ flexGrow: count }} />)}
            </div>
            <dl className="sandbox-breadth-counts">
              <div><dt>Rising</dt><dd>{numberFormat.format(breadth.rising)}</dd></div>
              <div><dt>Falling</dt><dd>{numberFormat.format(breadth.falling)}</dd></div>
              <div><dt>Unchanged</dt><dd>{numberFormat.format(breadth.unchanged)}</dd></div>
              <div><dt>Unavailable</dt><dd>{numberFormat.format(breadth.unavailable)}</dd></div>
            </dl>
            <p>Based on each company’s last two committed execution prices.</p>
            <p>Stale prices {numberFormat.format(breadth.stale)} · Unknown age {numberFormat.format(breadth.unknown_age)}. Both count toward totals.</p>
          </section>}
        </div>}
      </>}
      {(overview || exchange) && (
        <section className="panel sandbox-market-watch" aria-labelledby="sandbox-market-watch-title">
          <h2 id="sandbox-market-watch-title">Market watch</h2>
          <p>Last change compares the two latest executions in {unit}. A dash means a quote or trade is missing.</p>
          <div className="table-scroll" role="region" aria-label="Sandbox market watch" tabIndex={0}><table><thead><tr><th>Market</th><th>Best bid</th><th>Best ask</th><th>Spread</th><th>Last trade</th><th>Last change</th><th>Trade freshness</th><th>Inspect</th></tr></thead><tbody>
            {[{ ...world, key: "primary" }, ...(world.additional_markets ?? []).map(item => ({ ...item, key: String(item.instrument_id) }))].map(item => {
              const bid = item.bids[0]?.price, ask = item.asks[0]?.price, last = item.trades.at(-1)?.price;
              const instrumentId = item.key === "primary" ? world.instrument_id : item.key;
              const company = instrumentId === undefined ? undefined : companiesByInstrument.get(String(instrumentId));
              const previous = item.trades.at(-2)?.price;
              const change = company ? company.last_trade_change_minor :
                last !== undefined && previous !== undefined ? last - previous : undefined;
              const time = item.trades.at(-1)?.virtual_time_ns;
              const age = time === undefined ? null : BigInt(world.virtual_time_ns) - BigInt(time);
              const freshness = company?.price_freshness ?? (age === null || age < 0n ? null : age > 300_000_000_000n ? "stale" : "fresh");
              const display = (value?: number) => value === undefined ? "—" : numberFormat.format(value);
              return <tr key={item.key}>
                <th scope="row"><ResourceIcon symbol={item.asset_symbol} />{item.asset_symbol}</th>
                <td data-label="Bid">{display(bid)}</td>
                <td data-label="Ask">{display(ask)}</td>
                <td data-label="Spread">{display(bid !== undefined && ask !== undefined ? ask - bid : undefined)}</td>
                <td data-label="Last">{display(last)}</td>
                <td data-label="Change" className={!change ? "" : change > 0 ? "positive" : "negative"}>
                  {typeof change === "number" && Number.isSafeInteger(change) ? `${change > 0 ? "+" : ""}${numberFormat.format(change)}` : "—"}
                </td>
                <td data-label="Freshness">{last === undefined ? "No trade" : freshness ? freshness.toLowerCase().replaceAll("_", " ") : "Unavailable"}</td>
                <td><button aria-label={`View ${item.asset_symbol} market`}
                  aria-pressed={exchange ? (selectedMarket ? selectedInstrument : "primary") === item.key : undefined}
                  onClick={() => {
                    setSelectedInstrument(item.key);
                    if (overview) onOpenExchange?.();
                  }}>View →</button></td>
              </tr>;
            })}
          </tbody></table></div>
        </section>
      )}
      {overview && <>
        {(world.indices?.length ?? 0) > 0 && <section className="panel sandbox-indices"><h2>Market indices</h2><p>Issued-share capitalization weighted against genesis fundamental references; all constituents must trade. Values are rounded down and membership is fixed.</p><div className="table-scroll" tabIndex={0} role="region" aria-label="Sandbox market indices"><table><thead><tr><th>Index</th><th>Value</th><th>Base</th><th>Priced</th><th>Stale</th><th>Unknown age</th><th>Company IDs</th></tr></thead><tbody>{world.indices?.map(index => <tr key={index.index_id}><td>{index.name}</td><td>{index.value ?? (index.status === "OVERFLOW" ? "Overflow" : index.status === "INVALID_BASE" ? "Invalid base" : "Awaiting prices")}</td><td>{index.base_value}</td><td>{index.priced_companies} / {index.company_ids.length}</td><td>{index.stale_companies ?? "—"}</td><td>{index.unknown_age_companies ?? "—"}</td><td>{index.company_ids.join(", ")}</td></tr>)}</tbody></table></div></section>}
        {!!world.sectors?.length && <section className="panel sandbox-sector-summary" aria-labelledby="sandbox-sector-summary-title">
          <h2 id="sandbox-sector-summary-title">Sector capitalization</h2>
          <p>Totals use each company’s latest committed execution and issued shares.</p>
          <div className="table-scroll" tabIndex={0} role="region" aria-label="Sandbox sector capitalization">
            <table><thead><tr><th scope="col">Sector</th><th scope="col">Capitalization ({unit})</th><th scope="col">Companies priced</th><th scope="col">Stale</th><th scope="col">Unknown age</th></tr></thead>
              <tbody>{world.sectors.map(sector => <tr key={sector.sector}><th scope="row">{sector.sector}</th>
                <td>{validSandboxAmount(sector.market_cap_minor) ? numberFormat.format(BigInt(sector.market_cap_minor)) : sector.market_cap_status === "OVERFLOW" ? "Overflow" : "Unavailable"}</td>
                <td>{numberFormat.format(sector.priced_companies)} / {numberFormat.format(sector.company_count)}</td>
                <td>{sector.stale_companies ?? "—"}</td><td>{sector.unknown_age_companies ?? "—"}</td>
              </tr>)}</tbody>
            </table>
          </div>
        </section>}
        {world.index_history_supported === true && !!world.indices?.length && world.instance_id && <SandboxIndexHistory key={`index-history:${sandboxScope(world.world_id, world.instance_id)}`} path={path} worldId={world.world_id} routeId={world.world_route_id ?? world.world_id} instanceId={world.instance_id} revision={world.revision} indices={world.indices} />}
        {world.sector_history_supported === true && !!world.sectors?.length && world.instance_id && <SandboxSectorHistory key={`sector-history:${sandboxScope(world.world_id, world.instance_id)}`} path={path} worldId={world.world_id} routeId={world.world_route_id ?? world.world_id} instanceId={world.instance_id} revision={world.revision} currency={world.currency} sectors={world.sectors} />}
        {!!world.events?.length && <section className="panel" aria-labelledby="sandbox-event-summary">
          <h2 id="sandbox-event-summary">Scenario events</h2>
          <p>{numberFormat.format(world.events.filter(event => event.status === "ACTIVE").length)} active · {numberFormat.format(world.events.length)} configured</p>
          {onOpenEvents && <button type="button" className="subtle-button" onClick={onOpenEvents}>Inspect scenario events</button>}
        </section>}
      </>}
      {(overview || ownership) && <section className="panel sandbox-supply" aria-labelledby="sandbox-supply-title">
        <h2 id="sandbox-supply-title">Supply and ownership</h2>
        <p>Account totals at revision {numberFormat.format(world.revision)} include reserved balances. These checks compare ownership with genesis issuance; they do not verify individual order reservations.</p>
        <dl className="sandbox-supply-grid">
          <div><dt>{world.currency} issued / owned</dt><dd>{world.issued_cash === undefined || cashOwned === undefined ? "Unavailable" : `${numberFormat.format(BigInt(world.issued_cash))} / ${numberFormat.format(cashOwned)} ${emeralds ? "Emeralds" : "minor units"}`}</dd><dd>{cashConserved === undefined ? "Check unavailable" : cashConserved ? "Supply matches" : "Supply mismatch"}</dd></div>
          <div><dt>{market.asset_symbol} issued / owned</dt><dd>{selectedSupply === undefined || assetsOwned === undefined ? "Unavailable" : `${numberFormat.format(BigInt(selectedSupply))} / ${numberFormat.format(assetsOwned)} units`}</dd><dd>{assetsConserved === undefined ? "Check unavailable" : assetsConserved ? "Supply matches" : "Supply mismatch"}</dd></div>
        </dl>
        {(cashConserved === false || assetsConserved === false) && <p role="alert">Ownership does not match issued supply in this snapshot.</p>}
        <button className="subtle-button" disabled={checkingIntegrity} onClick={() => void checkIntegrity()}>{checkingIntegrity ? "Checking integrity…" : "Check ledger and exchange integrity"}</button>
        {integrityError && <p role="alert">{integrityError}</p>}
        {integrity && <p role={integrity.ledger_ok && integrity.exchange_ok && !integrity.storage_uncertain ? "status" : "alert"}>Integrity at revision {numberFormat.format(integrity.revision)}: ledger {integrity.ledger_ok ? "passed" : "failed"}; exchange and reservations {integrity.exchange_ok ? "passed" : "failed"}.{integrity.storage_uncertain ? " Checkpoint durability was unconfirmed at this revision." : ""}{integrity.revision !== world.revision ? " World revision has since changed." : ""}</p>}
      </section>}
      {ownership && <>
        <section className="panel sandbox-ownership"><h2>Participant ownership</h2><p>Researcher view: account balances, strategy parameters, and order ownership are privileged world information.</p><p>Total value includes cash and all owned assets marked at their latest committed trade; it is unavailable if a held asset has no trade price. Marks older than five virtual minutes are labelled stale.</p><div className="table-scroll" tabIndex={0} role="region" aria-label="Participant ownership"><table><thead><tr><th>Participant</th><th>Strategy</th><th>Schedule</th><th>Cash</th><th>Available cash</th><th>Cash reserved</th><th>Assets</th><th>Assets reserved</th><th>Total value</th><th>Inspect</th></tr></thead><tbody>{world.accounts.slice(visiblePage * 20, visiblePage * 20 + 20).map(a => {
          const configured = world.participants?.find(p => String(p.participant_id) === String(a.participant_id));
          const strategy = configured ? configured.strategy.toLowerCase().replaceAll("_", " ") : operatingRole(world.operations, a.participant_id) ?? "Manual or legacy";
          const strategyMarket = configured?.instrument_id && !sameId(configured.instrument_id, world.instrument_id)
            ? world.additional_markets?.find(m => sameId(m.instrument_id, configured.instrument_id))?.asset_symbol : world.asset_symbol;
          const holding = selectedMarket ? a.additional_assets?.find(h => sameId(h.instrument_id, selectedMarket.instrument_id)) : undefined;
          return <tr key={a.participant_id}><td>{a.participant_id}</td><td>{strategy}{configured && strategyMarket ? ` (${strategyMarket})` : ""}{configured && !world.autonomous_demo ? " (disabled)" : ""}</td><td>{configured ? `Every ${numberFormat.format(configured.interval_steps)} ${configured.interval_steps === 1 ? "step" : "steps"}, phase ${numberFormat.format(configured.phase)}` : "-"}</td><td>{numberFormat.format(BigInt(a.cash))}</td><td>{a.available_cash === undefined ? "-" : numberFormat.format(BigInt(a.available_cash))}</td><td>{numberFormat.format(BigInt(a.reserved_cash))}</td><td>{selectedMarket ? (holding ? numberFormat.format(BigInt(holding.assets)) : "-") : numberFormat.format(BigInt(a.assets))}</td><td>{selectedMarket ? (holding ? numberFormat.format(BigInt(holding.reserved_assets)) : "-") : numberFormat.format(BigInt(a.reserved_assets))}</td><td>{a.total_value_minor ?? (a.valuation_status === "OVERFLOW" ? "Overflow" : "Unavailable")}{(a.stale_instruments?.length ?? 0) > 0 ? " · stale marks" : ""}{(a.unknown_age_instruments?.length ?? 0) > 0 ? " · mark age unavailable" : ""}</td><td><button onClick={() => setInspectedParticipant(String(a.participant_id))} aria-label={`Inspect participant ${a.participant_id}`}>Inspect</button></td></tr>;
        })}</tbody></table></div>{pageCount > 1 && <div className="button-row"><button className="subtle-button" disabled={visiblePage === 0} onClick={() => setAccountPage(visiblePage - 1)}>Previous participants</button><span aria-live="polite">Page {visiblePage + 1} of {pageCount}</span><button className="subtle-button" disabled={visiblePage + 1 >= pageCount} onClick={() => setAccountPage(visiblePage + 1)}>Next participants</button></div>}</section>
        {inspectedAccount && <section className="panel sandbox-participant" aria-labelledby="participant-detail-title">
          <h2 id="participant-detail-title">Participant {inspectedAccount.participant_id} · researcher inspection</h2>
          {operatingRole(world.operations, inspectedAccount.participant_id) && <p>{operatingRole(world.operations, inspectedAccount.participant_id)} · operating account, excluded from trading.</p>}
          {inspectedConfig?.mandate && <p>Buy budget {numberFormat.format(inspectedConfig.mandate.risk_bps / 100)}% of free cash · Investment horizon {inspectedConfig.mandate.horizon} periods · Feed delay {inspectedConfig.mandate.feed_steps} steps · Reaction delay {inspectedConfig.mandate.decision_steps} steps · Sensitivity {inspectedConfig.mandate.sensitivity} · {inspectedConfig.mandate.reports ? inspectedConfig.mandate.eligible_period === null ? "Waiting for eligible earnings" : "Latest eligible period " + inspectedConfig.mandate.eligible_period : "No earnings feed"}</p>}
          <p>Private balances and configured strategy parameters are shown for research. Executions are limited to the histories retained in this snapshot{researchMarkets.some(item => item.trades_truncated) ? "; at least one market has older executions omitted" : ""}.</p>
          <p>Strategy: {inspectedConfig ? inspectedConfig.strategy.toLowerCase().replaceAll("_", " ") : operatingRole(world.operations, inspectedAccount.participant_id) ? "Trading disabled" : "manual or legacy"}{inspectedConfig && !world.autonomous_demo ? " (disabled)" : ""} · Schedule: {inspectedConfig ? `every ${numberFormat.format(inspectedConfig.interval_steps)} steps, phase ${numberFormat.format(inspectedConfig.phase)}` : "unavailable"} · Reference ticks: {inspectedConfig?.reference_ticks ?? "unavailable"} · Inventory limit: {inspectedConfig?.inventory_limit === undefined ? "unavailable" : numberFormat.format(BigInt(inspectedConfig.inventory_limit))}</p>
          {inventoryRisk && <p>Autonomous buy capacity in {inventoryRisk.symbol}: {numberFormat.format(inventoryRisk.room)} units at this revision. {inventoryRisk.countsPending ? `${numberFormat.format(inventoryRisk.counted)} units of outstanding manual buys count toward the limit; scheduler orders are replaced before the next decision.` : "This older participant model does not count pending buys."} Capacity can change before the next decision; manual orders are not limited by this setting.</p>}
          <p>Cash: {numberFormat.format(BigInt(inspectedAccount.cash))} {unit} · Reserved: {numberFormat.format(BigInt(inspectedAccount.reserved_cash))} · Available: {numberFormat.format(inspectedAccount.available_cash === undefined ? BigInt(inspectedAccount.cash) - BigInt(inspectedAccount.reserved_cash) : BigInt(inspectedAccount.available_cash))}</p>
          <h3>Portfolio valuation</h3><p>At revision {numberFormat.format(world.revision)} · Asset value: {inspectedAccount.asset_value_minor ?? "Unavailable"} · Total cash plus assets: {inspectedAccount.total_value_minor ?? "Unavailable"} {unit} · Status: {inspectedAccount.valuation_status?.toLowerCase() ?? "unavailable"}.</p>
          <p>Unpriced holdings: {instrumentNames(inspectedAccount.unpriced_instruments)} · Stale marks: {instrumentNames(inspectedAccount.stale_instruments)} · Unknown mark age: {instrumentNames(inspectedAccount.unknown_age_instruments)}.</p>
          <h3>Portfolio concentration</h3><p>Asset exposure: {exposurePercent(inspectedAccount.asset_value_minor, inspectedAccount.total_value_minor)} of total marked portfolio value. Largest position: {validSandboxId(inspectedAccount.largest_position_instrument_id) ? `${instrumentNames([inspectedAccount.largest_position_instrument_id])} · ${exposurePercent(inspectedAccount.largest_position_value_minor, inspectedAccount.total_value_minor)} of total` : inspectedAccount.largest_position_instrument_id === null && inspectedAccount.asset_value_minor === "0" && exposurePercent("0", inspectedAccount.total_value_minor) === "0.00%" ? "none" : "unavailable"}.</p><p>Percentages are rounded down to two decimal places and include reserved holdings and cash. Last-trade marks may be stale and do not guarantee liquidation value.</p>
          {inspectedAccount.sector_exposures !== undefined && <><h3>Sector exposure</h3>
            {inspectedAccount.sector_exposures === null ? <p>Sector weights require a complete portfolio valuation.</p> :
              inspectedAccount.sector_exposures.length === 0 ? <p>No asset holdings at this revision.</p> :
              <div className="table-scroll"><table aria-label="Participant sector exposure"><thead><tr><th>Sector</th><th>Marked value ({unit})</th><th>Share of total portfolio</th></tr></thead>
                <tbody>{inspectedAccount.sector_exposures.map(row => <tr key={JSON.stringify(row.sector)}><th scope="row">{row.sector ?? "Unclassified holdings"}</th><td>{numberFormat.format(BigInt(row.value_minor))}</td><td>{exposurePercent(row.value_minor, inspectedAccount.total_value_minor)}</td></tr>)}</tbody></table></div>}</>}
          <h3>Holdings</h3><p>Values use the latest committed trade in {unit}; marks can be stale and are not guaranteed sale proceeds.</p><div className="table-scroll" role="region" aria-label="Inspected participant holdings" tabIndex={0}><table><thead><tr><th>Instrument</th><th>Owned</th><th>Reserved</th><th>Available</th><th>Last trade</th><th>Mark age</th><th>Marked value</th></tr></thead><tbody>
            {(() => { const mark = holdingMark(world.instrument_id, world.trades.at(-1)?.price, inspectedAccount.assets); return <tr><td>{world.asset_symbol}</td><td>{numberFormat.format(BigInt(inspectedAccount.assets))}</td><td>{numberFormat.format(BigInt(inspectedAccount.reserved_assets))}</td><td>{numberFormat.format(BigInt(inspectedAccount.assets) - BigInt(inspectedAccount.reserved_assets))}</td><td>{mark.price}</td><td>{mark.freshness}</td><td>{mark.value}</td></tr>; })()}
            {(world.additional_markets ?? []).map(item => { const holding = inspectedAccount.additional_assets?.find(position => sameId(position.instrument_id, item.instrument_id)); const mark = holdingMark(item.instrument_id, item.trades.at(-1)?.price, holding?.assets); return <tr key={item.instrument_id}><td>{item.asset_symbol}</td><td>{holding ? numberFormat.format(BigInt(holding.assets)) : "Unavailable"}</td><td>{holding ? numberFormat.format(BigInt(holding.reserved_assets)) : "Unavailable"}</td><td>{holding ? numberFormat.format(BigInt(holding.assets) - BigInt(holding.reserved_assets)) : "Unavailable"}</td><td>{mark.price}</td><td>{mark.freshness}</td><td>{mark.value}</td></tr>; })}
          </tbody></table></div>
          <h3>Working orders</h3>{researchOrders.length === 0 ? <p>No working orders in this snapshot.</p> : <div className="table-scroll" role="region" aria-label="Inspected participant orders" tabIndex={0}><table><thead><tr><th>Market</th><th>Order</th><th>Side</th><th>Price</th><th>Remaining</th></tr></thead><tbody>{researchOrders.map(order => <tr key={order.order_id}><td>{order.symbol}</td><td>{order.order_id}</td><td>{order.side}</td><td>{order.price}</td><td>{order.remaining_quantity}</td></tr>)}</tbody></table></div>}
          <h3>Retained executions</h3>{researchTrades.length === 0 ? <p>No retained executions for this participant.</p> : <div className="table-scroll" role="region" aria-label="Inspected participant executions" tabIndex={0}><table><thead><tr><th>Market</th><th>Trade</th><th>Role</th><th>Price</th><th>Quantity</th></tr></thead><tbody>{researchTrades.map(trade => <tr key={`${trade.symbol}-${trade.trade_id}`}><td>{trade.symbol}</td><td>{trade.trade_id}</td><td>{trade.buyer_account_id === String(inspectedParticipant) ? "Buyer" : "Seller"}</td><td>{trade.price}</td><td>{trade.quantity}</td></tr>)}</tbody></table></div>}
          {world.participant_execution_history_supported && inspectedParticipant !== null && validSandboxId(selectedMarket?.instrument_id ?? world.instrument_id) && <SandboxParticipantHistory key={`${sandboxScope(world.world_id, world.instance_id)}:${inspectedParticipant}:${selectedMarket?.instrument_id ?? world.instrument_id}`} worldId={world.world_id} routeId={world.world_route_id} instanceId={world.instance_id} participantId={inspectedParticipant} instrumentId={(selectedMarket?.instrument_id ?? world.instrument_id)!} symbol={market.asset_symbol} currency={world.currency} unit={unit} />}
          <button className="subtle-button" onClick={() => setInspectedParticipant(null)}>Close participant inspection</button>
        </section>}
      </>}
      {exchange && <Suspense fallback={<p role="status">Loading research tools…</p>}>
        <SandboxResearch key={`${sandboxScope(world.world_id, world.instance_id)}:${selectedMarket?.instrument_id ?? world.instrument_id}`} worldId={world.world_id} routeId={world.world_route_id} instanceId={world.instance_id} instrumentId={selectedMarket?.instrument_id ?? world.instrument_id} symbol={market.asset_symbol} currency={world.currency} />
      </Suspense>}
      {overview && (world.checkpoint_compaction_supported || (world.checkpoint_export_supported && !world.storage_uncertain)) && <section className="panel" aria-labelledby="sandbox-storage-title">
        <h2 id="sandbox-storage-title">World storage</h2>
        {world.checkpoint_export_supported && !world.storage_uncertain && <p><a href={`${path}/checkpoint.bcp${downloadScope}`} download>Download world checkpoint</a> · Captures orders and ownership at download time. Store it privately. Resume a writable copy with <code>basalt_server --sandbox-restore PATH</code>.</p>}
        {world.checkpoint_compaction_supported && <>
          <p>Compacting renews the journal window and preserves the world. The lifetime order limit still applies. Pause the world first.{!world.durable && " This checkpoint stays in memory and expires on restart."}</p>
          <button className="subtle-button" disabled={busy || !!error || world.storage_uncertain || world.clock_mode !== "PAUSED"} onClick={() => void compactCheckpoint()}>{busy ? "Working…" : "Compact checkpoint"}</button>
          {compactMessage && <p role={compactError ? "alert" : "status"}>{compactMessage}</p>}
        </>}
      </section>}
    </div>}
  </>;
}
