import { useState } from "react";
import { Ranking } from "./Ranking";
import { Portfolio } from "./Portfolio";
import type { Controller, Session } from "./useSession";
import { Trajectory } from "./Trajectory";

export function Participants({ control, session }: { control: Controller; session: Session }) {
  const { result } = session;
  const { actors, markets } = result.inspection;
  const [id, choose] = useState(1);
  const actor = actors.find(a => a.id === id) ?? actors[0];
  const { balance, quote, news } = actor.local;
  const market = markets.find(m => m.id === actor.market);
  const rows = [
    ["Cash", actor.cash, balance.cash],
    ["Cash reserved", actor.reserved_cash, balance.reserved_cash],
    ["Cash available", actor.cash - actor.reserved_cash, balance.cash - balance.reserved_cash],
    ["Inventory", actor.assets, balance.assets],
    ["Inventory reserved", actor.reserved_assets, balance.reserved_assets],
    ["Inventory available", actor.assets - actor.reserved_assets, balance.assets - balance.reserved_assets],
    ["Best bid", market?.bid, quote.bid], ["Best ask", market?.ask, quote.ask], ["Last trade", market?.last, quote.last],
  ] as const;
  return <div className="ch-stack">
    {actor.positions && <Ranking data={result.inspection} choose={choose} />}
    <div className="ch-row">
      <label>Participant<select value={actor.id} onChange={e => choose(+e.target.value)}>
        {actors.map(a => <option value={a.id} key={a.id}>Actor {a.id} · {a.market}</option>)}
      </select></label>
      <span>{actor.busy ? "Decision or report pending" : "No pending strategy work"}</span>
    </div>
    <h2>{market?.name} · {actor.market}</h2>
    <Trajectory key={result.checkpoint.sha256+"-"+actor.id} control={control} session={session} id={actor.id} />
    <p>Cash is in minor units. Differences show what the participant has yet to learn.</p>
    <div className="table-scroll" tabIndex={0}><table aria-label="Account and market beliefs">
      <thead><tr><th>Measure</th><th>Exchange</th><th>Actor {actor.id}</th><th>State</th></tr></thead>
      <tbody>{rows.map(([title, actual, seen]) => <tr key={title}><td>{title}</td><td>{actual ?? "—"}</td>
        <td>{seen ?? "—"}</td><td className={actual === seen ? "" : "warning"}>{actual === seen ? "Aligned" : "Different"}</td></tr>)}</tbody>
    </table></div>
    <p>Balance as of {balance.as_of_ns} ns · Received at {actor.local.account_received_ns} ns<br />
      Quote sequence {quote.seq} · Received at {actor.local.market_received_ns} ns<br />
      {actor.local.gaps} skipped quote sequences · {actor.local.stale} stale updates</p>
    {actor.positions && <Portfolio actor={actor} result={result} />}
    <h3>Latest delivered financial statement</h3>
    {news ? <p>Period {news.period} · Profit {news.profit} · Dividends {news.dividends} · {news.failed ? "Failed" : "Operating"}
      <br />Received at {actor.local.news_received_ns} ns</p> : <p>No statement delivered to this actor yet.</p>}
    <details><summary>Participant snapshot</summary><pre tabIndex={0}>{JSON.stringify(actor.local, null, 2)}</pre></details>
  </div>;
}
