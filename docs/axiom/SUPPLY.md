# Who can keep buying?

## The operating loop

At issuance 740,000 minor BSC units go to one household, 240,000 to twelve treasuries and 1,000,000 to traders. Book ownership is explicit. The only consumer purchases services at fixed prices. A price increase would cut affordable quantity at fixed cash. There is no smooth price elasticity, shopping choice, substitution, savings target or feedback from securities wealth. A delighted shareholder cannot buy extra goods. The system is closed, yet money can leave the spending loop for the entire run.

```mermaid
flowchart LR
 H[Household] -->|final sales| D[Downstream firms]
 H -->|direct sales| U[Primary firms]
 D -->|input purchases| U
 U -->|payroll and optional bonus| H
 D -->|payroll and optional bonus| H
 D -->|dividends| I[Investor pool]
 U -->|dividends| I
 I -->|trades and fees within pool| I
```

Every close pays fixed bills first. Affordability, pre-funded wages and supplies, output limits and household cash constrain the accepted quantity. Producers use labour only on delivered units. Unused capacity expires. No inventories grow in the doubled-capacity experiment. If a buyer cannot fund a service early in the period, later wage receipts do not trigger a second pass. This amplifies the effects of ordering. Only the optional rotation changes who goes first. The [accounting audit](ACCOUNTING.md) follows the original eleven failures individually.

## A controlled supply cut

The fixed edges, with supplier first, are Basalt Materials → Slate Systems, Ember Energy → Quartz Networks, Cobalt Resources → Grove Foods, Atlas Logistics → Harbor Retail, Tidal Power → Vital Health and Forge Equipment → Cedar Care. The one-level graph precludes longer direct chains. The shared spending account allows indirect contagion or relief.

In [supply](../../experiments/axiom/supply.json), compare runs 7, 19 and 43. All use seed 1, 200 closes and suppressed decisions. Until close 9, Materials and Systems have 45,380 and 27,650 cash in each arm. Their output at 9 is 500 and 260 units. The upstream number includes 260 units for Systems.

| Period | Ordinary control output, upstream / downstream | Permanent stop | Five-period stop |
| --- | ---: | ---: | ---: |
| 10 | 500 / 260 | 0 / 0 | 0 / 0 |
| 14 | 250 / 130 | 0 / 0 | 0 / 0 |
| 15 | 250 / 130 | 0 / 0 | 250 / 130 |
| 60 | 500 / 260 | 0 / 0 | 500 / 260 |

The temporary loss ends at 15, during a seeded slowdown. Matching the control's output still leaves Materials with 35,680 against 59,260 cash. Without recovery, fixed bills of 2,200 and 450 continue. Materials fails at 32 and Systems at 73. The household finishes the persistent outage with 546,566 against 1,299 in control. Fewer competing purchases leave more cash for other producers. Run numbers follow case, horizon and seed order. Inspect `trace.gz` close records to see every period.

## Stress and sensitivity

Medians for six shocked training seeds over 200 periods, excluding trading. Sales and inputs are cumulative minor units. The [reference table](reference/medians.csv) also includes each 60-period comparison.

| Changed condition | Sales | Inputs | Failed |
| --- | ---: | ---: | ---: |
| None | 4,542,628 | 1,615,330 | 3 |
| Materials closed from 10 | 3,277,866 | 1,147,080 | 2 |
| Materials at 30% | 3,921,542 | 1,156,680 | 1 |
| Materials closed 10–14 | 4,600,889 | 1,643,240 | 3 |
| All capacity doubled for 100 periods | 4,520,183 | 1,602,895 | 3 |
| Systems demand ×1.9 for 30 periods | 4,495,034 | 1,588,280 | 4.5 |
| Fixed payroll tripled for 50 periods | 2,631,260 | 1,013,150 | 10 |
| Demand at 15% for 70 periods | 374,884 | 139,380 | 12 |
| No dividends | 4,542,628 | 1,615,330 | 3 |
| No initial household cash | 1,334,546 | 307,820 | 11 |
| Household cash 1,400,000 | 5,516,066 | 2,019,930 | 0 |

Permanent removal reduced sales on every paired seed, mean −1,262,901, exploratory 95% interval −1,287,952 to −1,236,472. It also reduced failures by one or two. Counting surviving companies alone rewards rationing. After failure the company reports zero demand, which also makes measured unmet units fall. The supply watch flag counts a shortfall coincident with supplier distress or full utilization. A cash constraint can coexist. The intervention identifies the consequence of a supply cut more directly than this flag.

Stopping dividends left every paired final sales and failure count unchanged here. Retained profits can also trap cash. The household can start at zero because payroll precedes orders. More opening household cash helps, at the expense of deployable trading capital. These observations make a simple issuance increase, dividend ban or universal capacity increase poor remedies.

## A non-linear payroll effect

The exploratory [factorial design](../../experiments/axiom/interaction.json) crossed two funding levels, two bonus policies and a 25% payroll increase in periods 10–109. Each cell used the same six seeds. Mean paired extra sales from that increase were +492,103 at low funding (300,000) and +533,251 at normal funding without a bonus. With a 25% bonus they were +605,212 and +186,750 respectively. At normal funding the bonus reduces the marginal sales effect by 346,501. At low funding it increases it by 113,109. The effect of one parameter depends on the others. Even when sales rise, low funding still yields median failures of 10 and 9.5 in the two high-cost cells.

The program pays overhead to the household. A moderate cost increase can therefore recycle corporate savings and improve aggregate demand. At three times the bill, a separate shorter trial depleted treasuries. Dollars of payroll expense in this world all go to one buyer. Changing that assumption, the network or household behaviour could reverse these results. These are conditional experiments, with no inference about real wage policy.
