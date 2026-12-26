"""Offline paired statistics agree with the desktop and support 1024 pairs."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from scripts.nexus_stats import family, paired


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
