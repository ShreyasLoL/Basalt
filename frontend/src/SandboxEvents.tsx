import { useState } from "react";
import { validSandboxId, type SandboxAmount } from "./sandboxAmount";

const eventLabels = { ACTIVE: "Active", SCHEDULED: "Scheduled", COMPLETED: "Completed" } as const;
type EventStatus = keyof typeof eventLabels;

export type SandboxEvent = {
  event_id: SandboxAmount;
  name: string;
  instrument_id: SandboxAmount;
  start_step: SandboxAmount;
  duration_steps: SandboxAmount;
  reference_delta_ticks: number;
  cadence_multiplier?: number;
  jitter_ticks?: number;
  status: EventStatus;
};

export function validSandboxEvent(event: SandboxEvent): boolean {
  return !!event && typeof event.name === "string" && !!event.name &&
    validSandboxId(event.event_id) && validSandboxId(event.instrument_id) &&
    validSandboxId(event.start_step) && validSandboxId(event.duration_steps) &&
    Number.isSafeInteger(event.reference_delta_ticks) && Math.abs(event.reference_delta_ticks) <= 1000 &&
    (event.cadence_multiplier === undefined || (Number.isSafeInteger(event.cadence_multiplier) && event.cadence_multiplier >= 1 && event.cadence_multiplier <= 16)) &&
    (event.jitter_ticks === undefined || (Number.isSafeInteger(event.jitter_ticks) && event.jitter_ticks >= 0 && event.jitter_ticks <= 100)) &&
    typeof event.status === "string" && Object.hasOwn(eventLabels, event.status);
}

const format = new Intl.NumberFormat();

export function SandboxEvents({ events, markets, revision }: {
  events: SandboxEvent[];
  markets: { instrument_id: SandboxAmount; asset_symbol: string }[];
  revision: number;
}) {
  const [state, setState] = useState<EventStatus | "">("");
  const [market, setMarket] = useState("");
  const symbols = new Map(markets.map(item => [String(item.instrument_id), item.asset_symbol]));
  const eventMarkets = [...new Set(events.map(event => String(event.instrument_id)))];
  const counts = { ACTIVE: 0, SCHEDULED: 0, COMPLETED: 0 };
  for (const event of events) counts[event.status]++;
  const visible = events.filter(event => (!state || state === event.status) && (!market || market === String(event.instrument_id)));

  return <section className="panel sandbox-event-workspace" aria-labelledby="sandbox-event-title">
    <h2 id="sandbox-event-title">Scenario events</h2>
    <p>Privileged researcher view · Revision {format.format(revision)}</p>
    <p>Events adjust participant references and decision cadence. Prices come from committed exchange trades.</p>
    {events.length === 0 ? <p>This world has no configured scenario events.</p> : <>
      <dl className="sandbox-event-counts">
        {Object.entries(eventLabels).map(([code, label]) => <div key={code}>
          <dt>{label}</dt><dd>{format.format(counts[code as EventStatus])}</dd>
        </div>)}
      </dl>
      <div className="sandbox-event-filters">
        <label>Event state <select value={state} onChange={event => setState(event.target.value as EventStatus | "")}>
          <option value="">All states</option>
          {Object.entries(eventLabels).map(([code, label]) => <option key={code} value={code}>{label}</option>)}
        </select></label>
        <label>Event market <select value={market} onChange={event => setMarket(event.target.value)}>
          <option value="">All markets</option>
          {eventMarkets.map(id => <option key={id} value={id}>{symbols.get(id) ?? id}</option>)}
        </select></label>
      </div>
      {visible.length === 0 ? <p role="status">No events match these filters.</p> : <div className="table-scroll" tabIndex={0} role="region" aria-label="Sandbox events">
        <table><thead><tr><th scope="col">Event</th><th scope="col">State</th><th scope="col">Market</th><th scope="col">Start step</th><th scope="col">Duration</th><th scope="col">Reference shift</th><th scope="col">Cadence divisor</th><th scope="col">Jitter</th></tr></thead>
          <tbody>{visible.map(event => <tr key={event.event_id}>
            <th scope="row">{event.name}</th><td>{eventLabels[event.status]}</td><td>{symbols.get(String(event.instrument_id)) ?? event.instrument_id}</td>
            <td>{format.format(BigInt(event.start_step))}</td><td>{format.format(BigInt(event.duration_steps))} steps</td>
            <td>{event.reference_delta_ticks > 0 ? "+" : ""}{format.format(event.reference_delta_ticks)} ticks</td>
            <td>{event.cadence_multiplier ?? "Unavailable"}</td><td>{event.jitter_ticks === undefined ? "Unavailable" : `${format.format(event.jitter_ticks)} ticks`}</td>
          </tr>)}</tbody>
        </table>
      </div>}
    </>}
  </section>;
}
