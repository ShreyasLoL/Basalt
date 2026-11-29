# Sandbox market indices

Genesis version 4 defines fixed index membership by company ID and an integer base value. New default worlds include Basalt Broad (all twelve companies), Innovation and Health (IDs 2, 3, 9, 10), and Real Economy (IDs 1, 4, 5, 6, 11, 12). Existing checkpoints keep their own definitions.

Each index is weighted by issued shares: `floor(base_value * sum(latest_execution_price * issued_shares) / sum(genesis_fundamental_reference * issued_shares))`. The denominator is a fixed reference basket, not a historical execution or an asserted market price. The default base is 10,000 integer index units. There is no rebalancing or constituent substitution.

The index is unavailable until every constituent has a committed execution. It does not fill missing prices with quotes or fundamentals. Arithmetic outside the supported unsigned range produces an explicit overflow status. The latest execution remains the observation until a later execution; no stale-price cutoff or historical index series is currently implemented.
