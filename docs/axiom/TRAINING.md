# Operating screen and choice before evaluation

At ada5886 the [screen](../../experiments/axiom/training.json) completed 84/84 runs. Each used 6,000 steps. No trading decision became due. The full 200 close records for each seed-42 scenario matched the corresponding actively traded 61e4187 run exactly for both model 11 and neutral model 12. No selection used market results. Median accumulated final sales across an equal number of steady and shock runs was the prespecified ranking metric. Steady replications give that condition equal weight, not six independent economic observations.

| Policy | Steady sales | Shock median sales | Steady failures | Shock median failures | Steady terminal HHI | Shock median terminal HHI |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Original | 4,266,208 | 4,542,628 | 8 | 3 | .503 | .339 |
| Rotating | 4,755,630 | 4,760,531 | 0 | 0 | .165 | .153 |
| 25% bonus | 5,183,926 | 5,284,744 | 2 | 0 | .301 | .202 |
| Both at 25% | 5,281,912 | 5,282,090 | 0 | 0 | .155 | .149 |
| 50% bonus | 6,056,560 | 5,516,066 | 0 | 0 | .202 | .142 |
| Both at 50% | 6,056,884 | 5,514,758 | 0 | 0 | .144 | .142 |

The pooled median was 5,808,544 for rotation plus 50% sharing and 5,806,366 for sharing alone. The former clears the labour guardrails (5,319,386 steady and 4,980,776 median shocked against 3,526,318 and 3,803,311.5), failure and concentration gates. Select it as the challenger. This small lead is sensitive to weighting. Sharing alone leads on median shock sales. Rotation alone prevented failures here yet ended with just 18 steady household units. Survival can conceal near exhaustion. Half of positive operating surplus is a strong redistribution policy with lower shareholder earnings, not an empirically fitted wage rule.

For the held-out stress case reduce household funding to 430,000, reallocate the difference to traders and raise all fixed costs to 145% for periods 30 through 119. Compare like-for-like under identical stress, including the same v8 schema. Keep full trading on. The selection is now locked.
