# Why the cycle at 20,108 fails

The [Nexus archive](OFFLINE.md) can index every retained execution in a verified SQLite file. Creating the file leaves live capacity unchanged. A new run still reserves space for all accepted order receipts.

The original Axiom worker with digest prefix 6fb6d5 reproduced the registered ORDER_CAPACITY marker in 45.36 seconds wall. A second, independent regression builds the same 96-trader equilibrium preset, seed 42, and inspects the entire world before and after the rejected step.

```powershell
python -B -m scripts.axiom.run experiments/axiom/capacity.json out/chronos-baseline/capacity --worker build-genesis-verify/basalt_axiom.exe --timeout 420
python -B -m scripts.axiom.verify out/chronos-baseline --study capacity
cmake --build build-genesis-verify --target basalt_chronos_capacity
.\build-genesis-verify\basalt_chronos_capacity.exe
```

The campaign exits 3 as expected. The [native regression](../../tests/chronos_capacity.cpp) exits zero only after checking the ledger, exchange and exact encoded state on both sides of the failure and after restoring and retrying.

| Last committed observation | Value |
| --- | ---: |
| Revision | 20,107 |
| Virtual ns | 20,107,000,000,001 |
| Lifetime accepted receipts | 99,992 |
| Working orders | 24 |
| Journal entries | 1 |
| Operating closes | 670 |
| Complete runtime image | 15,766,799 bytes |

The identical SHA-256 before and after rejection and recovery was `ca8988f31cbd34c12a6c8bc06882afd7a3d523c52b38165212fc42712447021d`. This includes ownership, reservations, execution history and the matching engine. Repeated steps compress into one journal entry. The runtime stages all actions in a cycle together. Eight remaining receipt slots are insufficient. The ninth eligible new reservation in staged order reaches the explicit check in ExchangeWorld::reservation_for_submission. The entire cycle rolls back, including earlier fills and cancels. The committed count therefore remains below 100,000.

Keep the ceiling. Old receipts are required for duplicate prevention, execution references and recovery. More journal space or a larger event queue cannot solve this limit. Redesign would require a durable receipt index and compatibility tests across archival boundaries. Event mode has a separate bounded pending queue and treats the financial limit as admission rejection. An in-flight message cannot consume a receipt until exchange processing.
