import { useState } from "react";
import { validSandboxAmount, type SandboxAmount } from "./sandboxAmount";

export type SandboxCompany = {
  company_id?: SandboxAmount;
  name: string;
  sector: string;
  instrument_id: SandboxAmount;
  outstanding_shares: string;
  fundamental_reference: number;
  last_trade_price: number | null;
  last_trade_change_minor?: number | null;
  market_cap_minor: string | null;
  market_cap_status: string;
  price_freshness?: string;
};

export type SandboxSector = {
  sector: string;
  company_count: number;
  priced_companies: number;
  stale_companies?: number;
  unknown_age_companies?: number;
  market_cap_minor: string | null;
  market_cap_status: string;
};

type ListedMarket = { instrument_id: SandboxAmount; asset_symbol: string };
const numberFormat = new Intl.NumberFormat();

function exactAmount(value: unknown, fallback = "Unavailable"): string {
  return validSandboxAmount(value) ? numberFormat.format(BigInt(value)) : fallback;
}

function capitalization(value: string | null, status: string): string {
  return exactAmount(value, status === "OVERFLOW" ? "Overflow" : "Awaiting executions");
}

export function SandboxCompanies({ companies, sectors, markets, instrument, revision, currency, onOpenExchange }: {
  companies: SandboxCompany[];
  sectors: SandboxSector[];
  markets: ListedMarket[];
  instrument?: SandboxAmount;
  revision: number;
  currency: string;
  onOpenExchange?: (id: SandboxAmount) => void;
}) {
  const [sectorFilter, setSectorFilter] = useState("");
  const [inspected, setInspected] = useState<SandboxAmount | undefined>();
  const marketNames = new Map(markets.map(item => [String(item.instrument_id), item.asset_symbol]));
  const sectorNames = [...new Set(companies.map(company => company.sector))].sort((a, b) => a.localeCompare(b));
  const filter = sectorNames.includes(sectorFilter) ? sectorFilter : "";
  const visible = filter ? companies.filter(company => company.sector === filter) : companies;
  const current = visible.find(company => String(company.instrument_id) === String(inspected ?? instrument)) ?? visible[0];
  const sector = current ? sectors.find(item => item.sector === current.sector) : undefined;
  const symbol = current ? marketNames.get(String(current.instrument_id)) : undefined;

  if (!current) return <section className="panel" aria-labelledby="sandbox-company-directory">
    <h2 id="sandbox-company-directory">Company directory</h2>
    <p>This world has no registered companies.</p>
  </section>;

  return <div className="sandbox-companies-layout">
    <section className="panel" aria-labelledby="sandbox-company-directory">
      <div className="section-heading sandbox-company-filter">
        <h2 id="sandbox-company-directory">Company directory</h2>
        <label>Company sector <select value={filter} onChange={event => setSectorFilter(event.target.value)}>
          <option value="">All sectors</option>
          {sectorNames.map(name => <option key={name}>{name}</option>)}
        </select></label>
      </div>
      <div className="table-scroll sandbox-company-table" tabIndex={0} role="region" aria-label="Sandbox listed companies">
        <table><thead><tr><th scope="col">Company</th><th scope="col">Market</th><th scope="col">Sector</th><th scope="col">Last trade</th><th scope="col">Inspect</th></tr></thead>
          <tbody>{visible.map(company => <tr key={company.instrument_id}>
            <th scope="row">{company.name}</th><td>{marketNames.get(String(company.instrument_id)) ?? "Unavailable"}</td>
            <td>{company.sector}</td><td>{exactAmount(company.last_trade_price)}</td>
            <td><button type="button" aria-controls="sandbox-company-detail" aria-pressed={company === current} aria-label={`Inspect ${company.name}`} onClick={() => setInspected(company.instrument_id)}>Inspect</button></td>
          </tr>)}</tbody>
        </table>
      </div>
    </section>
    <section className="panel sandbox-company-detail" id="sandbox-company-detail" aria-labelledby="sandbox-company-heading">
      <h2 id="sandbox-company-heading">{current.name}</h2>
      <p>{current.sector} · Revision {numberFormat.format(revision)}</p>
      <dl className="sandbox-company-facts">
        <div><dt>Company ID</dt><dd>{exactAmount(current.company_id)}</dd></div>
        <div><dt>Instrument</dt><dd>{symbol ? `${symbol} · ` : ""}{exactAmount(current.instrument_id)}</dd></div>
        <div><dt>Outstanding shares</dt><dd>{exactAmount(current.outstanding_shares)}</dd></div>
        <div><dt>Genesis fundamental reference</dt><dd>{exactAmount(current.fundamental_reference)} {currency} minor units</dd></div>
        <div><dt>Last committed execution</dt><dd>{exactAmount(current.last_trade_price)} {current.last_trade_price !== null && `${currency} minor units`}</dd></div>
        <div><dt>Price freshness</dt><dd>{current.price_freshness?.toLowerCase().replaceAll("_", " ") ?? "Unavailable"}</dd></div>
        <div><dt>Market capitalization ({currency} minor units)</dt><dd>{capitalization(current.market_cap_minor, current.market_cap_status)}</dd></div>
        {sector && <>
          <div><dt>Sector capitalization ({currency} minor units)</dt><dd>{capitalization(sector.market_cap_minor, sector.market_cap_status)}</dd></div>
          <div><dt>Sector companies priced</dt><dd>{numberFormat.format(sector.priced_companies)} / {numberFormat.format(sector.company_count)}</dd></div>
        </>}
      </dl>
      <p>Capitalization uses issued shares and the last committed execution price. Sector capitalization requires a price for every constituent.</p>
      {symbol && onOpenExchange && <button type="button" className="primary-button" onClick={() => onOpenExchange(current.instrument_id)}>Open {symbol} in Sandbox Exchange</button>}
    </section>
  </div>;
}
