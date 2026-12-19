# 12. How would you know whether the change helped?

A friend says, “Give the workers a bonus and the companies will do better.” Write down a prediction before running anything. Are you predicting more purchases, fewer failures or larger profits? Companies pay the bonus, so it might increase sales while reducing retained earnings. Different definitions can reverse your verdict.

## Why run the same world twice?

A seed is a number used to generate repeatable variation. BASALT can work out the side of a noise order from the seed, decision step and participant ID. It can work out a background event from the seed and the period block. Imagine numbered pages of random instructions. Looking up a page does not move anyone else's bookmark. The actual implementation computes those values with integer mixing. An extra observation should never change what a trader draws.

Use the same seed for the original world and for the intervention. Hold everything else fixed. You now have a **pair**. The two versions need not follow identical paths. If one trader acts differently the next may see a different price. The point is to remove an avoidable difference in background conditions.

```mermaid
flowchart TD
 S[Seed 42] --> C[Original rules]
 S --> B[Bonus rules]
 C --> X[Sales in control]
 B --> Y[Sales in treatment]
 X --> D[Treatment minus control]
 Y --> D
 D --> R[Repeat for other seeds]
 R --> M[Distribution of paired changes]
```

A Monte Carlo experiment repeats a calculation with varied random inputs to estimate a distribution. Six seeds with 200 closes each give six whole-world outcomes. They do not give 1,200 independent economies. Yesterday's account balances determine what can be spent today. In steady mode the background economy can follow exactly the same path across all seeds even when trades vary.

## A small uncertainty calculation

Suppose five paired changes in consumption were −2, 0, 2, 5 and 10. The mean is 15/5 = 3. The median is two. The middle half runs from zero to five under the quantile convention here. A large win pushes the mean up. Negative two shows that a rule that helps on average can still hurt.

To see how sensitive the mean is to this small sample, draw five entries with replacement. You might draw −2, −2, 0, 2 and 5, producing a mean of 0.6. Another draw could contain ten three times. Repeat 2,000 times, sort the means and read off the 2.5th and 97.5th percentiles. This is a percentile bootstrap confidence interval. It estimates sampling uncertainty under resampling assumptions. It cannot detect a missing industry, an unrealistic household, a programming error or a bad choice of seeds. It is also different from an interval for the next outcome.

Try the actual function from the repository root.

```powershell
python -B -c "from scripts.axiom.stats import paired; print(paired(dict.fromkeys(range(5),0),dict(enumerate([-2,0,2,5,10]))))"
```

Read `n`, `positive_fraction`, `mean` and `mean_ci95`. Replace the changes with five threes. The program suppresses the interval. If you remove one observation it will also decline to report an interval. A conventional error bar can look deceptively precise when the effective sample is tiny.

## From sensitivity to validation

**Sensitivity** asks what changes when you move a setting. **Interaction** asks whether that answer depends on another setting. Increasing fixed wages may put useful spending power in the household's hands when companies have spare funds. When firms are already short of cash, those same bills can trigger failure. The [factorial study](../axiom/SUPPLY.md) changes cost, funding and bonus rules in combination to test this.

**Calibration** chooses settings using stated objectives. **Validation** tests the chosen rule on examples left out of that choice. Trying enough rules on the same few seeds makes it easy to select a lucky accident. This is overfitting. If you change the rule after reading the evaluation results, those results become development data and you need new tests.

Axiom's training screen selected a 50% share of positive surplus and rotating access to consumers. On new shocked seeds median failures fell from 3.5 to zero. How can half a company fail? Eight runs have two middle values. Three and four average to 3.5. No individual run contains a fractional failure.

The fraction of samples with a price on both sides also fell from 58% to 48.75%. That is 9.25 **percentage points**. The predeclared warning limit was five. When lower starting spending power came together with higher costs, both arms still lost a median of ten companies. We kept the existing presets. Reporting the guardrail failure is part of the experiment.

## What emerged?

An imposed maker pause is a scheduled intervention. An input outage chosen by the seed is an external event. The time at which a dependent firm exhausts cash is calculated from many previous payments. Group outcomes that arise from these interactions are called emergent behaviour. Ask whether a result is literally set by a rule, indirectly encouraged by it or robust across several alternatives. BASALT hardcodes neither the final number of surviving companies nor the final transaction price. It does hardcode how participants respond to failure, which strongly influences extreme trades.

**Exercise.** Use [the validation plan](../../experiments/axiom/validation.json). Predict the most likely adverse effect of distributing profits. Compare your prediction with [the registered criteria](../axiom/DESIGN.md), then reproduce the study and inspect one disagreeable result. Write down the seed, case, observation interval and limit of your conclusion. Counting all the interesting results you looked at helps explain why a single apparently strong association might be accidental.

[Continue to replay and performance](06-REPLAY.md)
