// Definitions follow the run-report conventions in docs/BACKTESTING.md.
const groups = {
  "Return and risk": {
    "Total return": "Change in equity as a fraction of starting equity.",
    "Benchmark-relative return": "Strategy return minus benchmark return over the same interval.",
    "CAGR": "Annualized compound growth between starting and ending equity.",
    "Volatility": "Annualized sample standard deviation of periodic returns.",
    "Sharpe": "Annualized mean excess return divided by its sample standard deviation.",
    "Sortino": "Annualized mean excess return divided by downside deviation.",
    "Maximum drawdown": "Largest fractional decline from a previous equity peak.",
    "Calmar": "CAGR divided by maximum drawdown.",
  },
  "Trade outcomes": {
    "Win rate": "Profitable closed round trips divided by all closed round trips.",
    "Profit factor": "Gross realized gains divided by absolute gross realized losses.",
    "Average win/loss": "Mean winning trade divided by the absolute mean losing trade.",
    "Expectancy": "Probability-weighted gain or loss per closed trade.",
    "Trade count": "Completed round trips and individual executions are counted separately.",
  },
  "Execution and exposure": {
    "Turnover": "Absolute traded notional divided by average equity.",
    "Exposure": "Time-weighted gross notional relative to equity, with peak exposure reported separately.",
    "Fee impact": "Fees relative to starting equity and gross pre-fee profit.",
    "Slippage impact": "Difference between simulated fills and their reference prices.",
    "Capacity": "Model estimate of executable quantity or notional under participation, liquidity and risk limits.",
  },
};

export function MetricReference() {
  return <details className="metric-reference"><summary>Metric definitions</summary>
    <div className="reference-grid">{Object.entries(groups).map(([group, definitions]) =>
      <section className="panel" key={group}><h2>{group}</h2>
        <dl>{Object.entries(definitions).map(([name, definition]) =>
          <div key={name}><dt>{name}</dt><dd>{definition}</dd></div>)}</dl>
      </section>)}</div>
  </details>;
}
