# A closed service economy

## Decision 1. Explicit funding

Genesis 7 and participant model 11 opt into operating cycles. Existing worlds retain their own rules. A single pooled household buys perishable services and supplies labour. Each issuer has one separate treasury. These accounts have no shares, cannot submit orders or receive trading fees, and are funded by explicit allocations within the fixed issue. Trader cash and shares are ordinary Genesis accounts. A company’s share price is the result of exchange trades. Neither that mark nor a calculated capitalisation is spendable cash or an operating asset.

| Payment | Debit | Credit | Basis |
| --- | --- | --- | --- |
| Fixed operating expense | Company | Household | Contract labour per cycle, paying prior arrears first |
| Input service | Downstream company | Supplier company | Units actually sourced times the supplier service price |
| Variable labour | Producer | Household | Per produced unit including intermediate services |
| Final consumption | Household | Producer | Delivered units times service price |
| Dividend | Company | Current registered holders | Integer per-share distribution from profitable operations, including holders of reserved shares |

Use only available minor units and existing checked transfers. Zero amounts require no transfer. Services expire at delivery. No tradable inventory, cash-equivalent capacity, outside subsidy, tax, borrowing market or interest is assumed. The downstream producer needs one supplier unit per final unit. Suppliers are primary producers with no further input. This one-tier graph prevents circular claims. Upstream supply used for a customer depletes the same capacity available to other buyers.

## Decision 2. Ordering and statements

At a close, before that step's market decisions, apply operating shocks, collect payroll, then process final orders in stable company order. Ration by demand, cash and remaining capacity. A buyer must fund its inputs before collecting revenue. A supplier must be able to produce. An unfunded order is skipped or reduced. This deterministic priority can disadvantage later companies. Record external sales and intermediate sales separately. Only final consumption counts toward aggregate final output.

Cash is the only corporate balance sheet asset. Unpaid fixed labour is a liability and an equal household receivable. Accrue the entire current fixed cost once. Paying old arrears reduces both cash and liability. Operating profit equals revenue minus consumed inputs, variable labour and accrued fixed cost. Closing equity equals cash minus outstanding labour debt. Reconcile opening equity plus profit plus any debt forgiveness minus distributions with closing equity. Never add marked shareholder wealth to issuer equity to measure money supply.

Pay labour arrears from available receipts before dividends. Persistent arrears trigger failure after a configurable consecutive count. Write off any remaining uncollectible household claim explicitly with matching liability relief. The entity ceases production permanently. Shares remain issued and owned, with no redemption, forced cancellation or synthetic mark. Holders may still trade residual claims, including speculative purchases, through normal settlement. The zero operating outlook is distinct from a historical execution mark.

A dividend budget is the configured fraction of positive profit, limited by available cash after obligations. Divide by all issued shares rounding down and retain any remainder. Every holder receives the same integer rate on shares owned before this step’s trades.

## Decision 3. Persistence and information

Use the authoritative virtual clock, not wall time. A completed close and its orders publish together or neither does. Reconstruct closes from the pinned model, seed, number of periods and time-ordered fill receipts, including quiet periods. Compare reconstructed ownership against stored accounts before accepting a checkpoint. Manual trades at the closing timestamp occur after the close. Version changes require explicit opt-in through a fresh world, with no reinterpretation of old balances.

The operator may inspect current statements. Traders receive only eligible delayed observations and their own capital constraints. Operating shocks change real inputs. A weak result can change a trader’s willingness to bid but cannot write an execution, valuation mark or candle. This is a reproducible model for experiments. Empirical calibration is outside these assumptions.
