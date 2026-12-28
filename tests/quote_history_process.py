"""Verify the shipped synthetic quote history against two fresh server processes."""
import json
from pathlib import Path
import sys
import unittest
from urllib.request import urlopen

from isolated_server import isolated_server


class StartupHistory(unittest.TestCase):
    def read_session(self):
        with isolated_server(executable) as origin:
            def get(path):
                with urlopen(origin + "/api/v1/" + path, timeout=10) as response:
                    self.assertEqual(response.status, 200)
                    self.assertEqual(response.headers["Cache-Control"], "no-store")
                    return json.load(response)

            health = get("health")
            self.assertIs(health["historical_bars_available"], True)
            self.assertEqual(health["historical_bar_intervals"], ["1s", "1m"])
            reads = ("portfolio/1", "data-sources", "strategies", "instruments/9001/snapshot?depth=20")
            before = [get(path) for path in reads]
            path = "instruments/9001/bars?interval="
            minute = get(path + "1m&limit=300")
            seconds = get(path + "1s&limit=300")
            self.assertEqual(minute, get(path + "1m&limit=300"))
            self.assertEqual(before, [get(path) for path in reads])
            self.assertEqual(get("instruments/9002/bars?interval=1m")["bars"], [])
            self.assertEqual(seconds["bars"][-1]["close_micro"], before[-1]["quote"]["lastPrice"])
            return minute, seconds

    def test_reproducible_quote_windows(self):
        minute, seconds = self.read_session()
        self.assertEqual((minute, seconds), self.read_session())
        prices = [1008500, 1003500, 1004000, 1004500, 1005000, 1005500,
                  1006000, 1006500, 1007000, 1007500, 1008000, 1008500]
        start = 1_800_000_000_000_000_000
        for window in (minute, seconds):
            self.assertEqual(window["provider"], "SYNTHETIC")
            self.assertEqual(window["priceUnit"], "MICRO_INR")
            self.assertEqual(window["basis"], "QUOTE")
            self.assertEqual(window["instrumentId"], "9001")
            self.assertEqual(window["as_of_ns"], str(start + 12_000_000_000))
            self.assertFalse(window["limited"] or window["history_truncated"])
        self.assertEqual(len(seconds["bars"]), len(prices))
        for i, (bar, price) in enumerate(zip(seconds["bars"], prices), 1):
            self.assertEqual(bar["open_time_ns"], start + i * 1_000_000_000)
            self.assertEqual(bar["quote_count"], 1)
            self.assertEqual(bar["finalized"], i < 12)
            for field in ("open_micro", "high_micro", "low_micro", "close_micro"):
                self.assertEqual(bar[field], price)
        self.assertEqual(minute["bars"], [{
            "open_time_ns": start, "open_micro": prices[0], "high_micro": max(prices),
            "low_micro": min(prices), "close_micro": prices[-1], "quote_count": 12, "finalized": False,
        }])


if __name__ == "__main__":
    executable = Path(sys.argv.pop(1))
    unittest.main()
