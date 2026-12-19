"""Screen economic warning boundaries without prescribing simulation outcomes."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from equilibrium_experiment import warnings


class ReviewFlags(unittest.TestCase):
    def screen(self, **changes):
        row = dict(traders="100", idle="0", paired="1", max_deviation="0.2",
                   top_share="0.01", leader_side_share="0.4", marked_samples="10",
                   last_mark="300", steps="600", failed_firms="0")
        return set(filter(None, warnings(dict(row, **changes)).split("|")))

    def test_missing_marks_are_not_zero_wealth(self):
        self.assertEqual(self.screen(marked_samples="0", last_mark="", top_share="",
                                     leader_side_share="", max_deviation=""), {"insufficient-marks"})

    def test_positive_prices_can_still_collapse(self):
        self.assertFalse(self.screen(max_deviation="0.899"))
        self.assertEqual(self.screen(max_deviation="0.90", failed_firms="1", steps="601"),
                         {"price-excursion", "corporate-failure", "stale-valuation-window"})

    def test_independent_concentration_and_liquidity_reviews(self):
        self.assertEqual(self.screen(idle="0.5", paired="0.24", top_share="0.051",
                                     leader_side_share="0.501"),
                         {"stagnation", "one-sided", "wealth-tail", "style-dominance"})


if __name__ == "__main__":
    unittest.main()
