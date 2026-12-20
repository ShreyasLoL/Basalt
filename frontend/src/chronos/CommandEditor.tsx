import { NumberField, TimeField } from "./Fields";
import type { Command } from "./model";
import type { EditorProps } from "./WorldEditor";

export function CommandEditor({ draft, change }: EditorProps) {
  const { commands } = draft;
  const update = (commands: Command[]) => change({ commands });
  const next = Array.from({ length: commands.length + 1 }, (_, i) => i + 1).find(id => !commands.some(c => c.order === id))!;
  return <div className="ch-stack">
    <p>Actor 1 trades instrument 9001. The assignment repeats every 12 actors, so 1, 13 and 25 share a market. Send times are absolute.</p>
    {commands.map((c, i) => {
      const patch = (values: Partial<Command>) => update(commands.map((row, j) => j === i ? { ...row, ...values } : row));
      const market = c.actor > 0 ? 9001 + (c.actor - 1) % 12 : "—";
      return <details key={i} open={commands.length <= 3 || i === commands.length - 1}>
        <summary>#{i+1} · {c.action.toUpperCase()} · Actor {c.actor || "—"} · {market}</summary>
        <div className="ch-grid">
          <label>Action<select value={c.action} onChange={e => patch({ action: e.target.value as Command["action"],
            price: c.price ?? 50, quantity: c.quantity ?? 1 })}>
            <option value="buy">Buy</option><option value="sell">Sell</option><option value="cancel">Cancel</option>
          </select></label>
          <NumberField label="Actor" value={c.actor} min={1} max={draft.world.population ?? 96} onChange={actor => patch({ actor })} />
          <TimeField label="Send (ns)" value={c.send_ns} onChange={send_ns => patch({ send_ns })} />
          <NumberField label={c.action === "cancel" ? "Target order ID" : "Order ID"} min={1} value={c.order} onChange={order => patch({ order })} />
          {c.action !== "cancel" && <>
            <NumberField label="Limit price" min={1} value={c.price ?? 50} onChange={price => patch({ price })} />
            <NumberField label="Quantity" min={1} value={c.quantity ?? 1} onChange={quantity => patch({ quantity })} />
          </>}
        </div>
        <div className="ch-row">
          <button className="text-button" onClick={() => update(commands.filter((_, j) => j !== i))}>Remove #{i+1}</button>
          {c.action !== "cancel" && <button className="text-button" disabled={commands.length >= 256}
            onClick={() => update([...commands, { actor: c.actor, action: "cancel", order: c.order, send_ns: c.send_ns }])}>
            Schedule cancel</button>}
        </div>
      </details>;
    })}
    <button className="subtle-button" disabled={commands.length >= 256} onClick={() => update([...commands,
      { actor: 1, action: "buy", send_ns: "1", order: next, price: 50, quantity: 1 }])}>Add instruction</button>
  </div>;
}
