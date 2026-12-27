"""Offline paired statistics agree with the desktop and support 1024 pairs."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from scripts.nexus_stats import family, paired
from scripts.nexus_bench import compare


class BenchmarkTests(unittest.TestCase):
    def test_exact_decimal_tolerance_accepts_boundary_and_rejects_half_nanosecond_overrun(self):
        def sample(median):
            return {"cases":{"race":{"runs":4,"sha256":"a"*64,"events":28,
                                     "median_ns":median,"min_ns":50,"max_ns":180}}}
        compare(sample(115),sample(100),.15)
        with self.assertRaisesRegex(ValueError,"regression"):
            compare(sample(115.5),sample(100),.15)

    def test_performance_gate_requires_valid_measurements_and_same_work(self):
        def sample(**changes):
            return {"cases":{"race":{"runs":5, "sha256":"a"*64, "events":28, "median_ns":100,
                                     "min_ns":50, "max_ns":180, **changes}}}
        compare(sample(median_ns=125),sample(),.25)
        with self.assertRaisesRegex(ValueError,"regression"):
            compare(sample(median_ns=126),sample(),.25)
        with self.assertRaisesRegex(ValueError,"divergence"):
            compare(sample(events=27),sample(),.25)
        for bad in ({"median_ns":float("nan")},{"max_ns":90},{"min_ns":-5},{"runs":1}):
            with self.subTest(bad=bad), self.assertRaisesRegex(ValueError,"measurements"):
                compare(sample(),sample(**bad),.25)


class StatisticsTests(unittest.TestCase):
    def test_desktop_reference(self):
        data = paired([1,2,3,4,5,6])
        self.assertEqual(data["sign"],.03125)
        self.assertEqual(data["median"],3.5)
        self.assertEqual(data["interval"],[1,6])
        self.assertEqual(data["omit_one"],[3,4])

    def test_sparse_changes(self):
        data = paired([-3,-3,0])
        self.assertEqual(data["sign"],.5)
        self.assertIsNone(data["interval"])
        self.assertIsNone(paired([0])["omit_one"])
        self.assertIsNone(paired([0,0])["sign"])

    def test_maximum_campaign(self):
        self.assertEqual(paired([1]*1024)["sign"],2**-1023)
        self.assertEqual(paired([-1,1]*512)["sign"],1)
        self.assertEqual(paired([0]*1024)["interval"],[0,0])

    def test_holm_adjustment(self):
        result = family({"a":[1]*6, "b":[0]*6, "c":[-1]*6})
        self.assertEqual(result["a"]["holm"],.09375)
        self.assertEqual(result["c"]["holm"],.09375)
        self.assertIsNone(result["b"]["holm"])


if __name__ == "__main__":
    unittest.main()
