import genesis from "./emerald-genesis.json";
import type { SandboxAmount } from "./sandboxAmount";

export function worldLabel(id: string) {
  return id.replace(/^[vd]-[a-f0-9]{32}-(?=.)/, "");
}

// Original faceted cuts for the Sandbox. The adjacent text always names the item.
export function ResourceIcon({ symbol }: { symbol: string }) {
  if (symbol !== "EMERALD" && symbol !== "DIAMOND" && symbol !== "NETHERITE") return null;
  const shape = {
    EMERALD: <>
      <path fill="#209e78" d="M10 1h12l6 7v16l-6 7H10l-6-7V8z" />
      <path fill="#80fbc4" d="M10 1h12l-3 6h-6L9 11 4 8z" />
      <path fill="#4cdba1" d="m22 1 6 7-5 3-4-4zM4 8l5 3v10l-5 3z" />
      <path fill="#106452" d="m4 24 5-3 4 4h6l4-4 5 3-6 7H10z" />
      <path fill="#28bc85" d="M13 7h6l4 4v10l-4 4h-6l-4-4V11z" />
      <path fill="#dbffeb" d="M13 7h6l-6 4-4 7v-7z" />
    </>,
    DIAMOND: <>
      <path fill="#42bbdc" d="M1 12 8 4h16l7 8-15 17z" />
      <path fill="#9af2ff" d="m1 12 7-8h16l7 8z" />
      <path fill="#2481ba" d="M1 12h9l6 17zm21 0h9L16 29z" />
      <path fill="#e6fdff" d="m1 12 7-8 2 8zm9 0 6-8 6 8z" />
      <path fill="#76e6f8" d="M10 12h12l-6 17z" />
    </>,
    NETHERITE: <>
      <path fill="#71637f" d="m1 16 3-7 15-6 10 5 2 8-17 10-13-6z" />
      <path fill="#c0abc8" d="m4 9 15-6 10 5-16 7z" />
      <path fill="#504560" d="m13 15 16-7 2 8-17 10z" />
      <path fill="#8f7e9e" d="m9 9 10-4 5 3-11 4z" />
      <path fill="#f0dbff" d="m4 9 9 4 16-5-16 8z" />
    </>,
  }[symbol];
  return shape ? <svg className="resource-icon" aria-hidden="true" viewBox="0 0 32 32">{shape}</svg> : null;
}

export function EmeraldPreview() {
  const [, cash, diamonds] = genesis.allocations[0];
  const [rare] = genesis.additional_instruments;
  const reference = (id: number) => genesis.participants.find(row => row[6] === id)?.[3];
  return <div className="emerald-preview">
    <div className="resource-strip">
      <span><ResourceIcon symbol="EMERALD" />Emeralds · cash</span>
      <span><ResourceIcon symbol="DIAMOND" />Diamond · {reference(genesis.instrument_id)} Emeralds</span>
      <span><ResourceIcon symbol="NETHERITE" />Netherite · {reference(rare.instrument_id)} Emeralds</span>
    </div>
    <p>Traders use these starting values when placing orders. Prices move as orders match. Participant 1 starts with {cash.toLocaleString()} Emeralds, {diamonds} Diamonds and {rare.allocations[0][1]} Netherite.</p>
  </div>;
}

export function EmeraldHoldings({ cash, diamonds, netherite }: {
  cash: SandboxAmount; diamonds: SandboxAmount; netherite: SandboxAmount;
}) {
  const items = [
    ["EMERALD", "Emeralds", cash],
    ["DIAMOND", "Diamonds", diamonds],
    ["NETHERITE", "Netherite", netherite],
  ] as const;
  return <section className="panel emerald-holdings" aria-labelledby="emerald-holdings-title">
    <h2 id="emerald-holdings-title">Participant 1 <small>Including reserved balances</small></h2>
    <dl>{items.map(([symbol, label, value]) => <div key={symbol}>
      <dt><ResourceIcon symbol={symbol} />{label}</dt>
      <dd>{BigInt(value).toLocaleString()}</dd>
    </div>)}</dl>
  </section>;
}
