import gzip
import http.client
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest import mock

from scripts import benchmark_sandbox_http, dependency_sbom, equilibrium_experiment
from scripts.axiom.analyze import summarize
from scripts.axiom.archive import Inspection


class ScriptsRegressions(unittest.TestCase):
    def test_dependency_sbom_does_not_mutate_package_lock(self):
        pin_lock = {"dependencies": []}
        package_lock = {
            "packages": {
                "": {
                    "dependencies": {"alpha": "1.0.0"},
                    "devDependencies": {"beta": "2.0.0"},
                    "optionalDependencies": {"gamma": "3.0.0"},
                },
                "node_modules/alpha": {"version": "1.0.0"},
                "node_modules/beta": {"version": "2.0.0"},
                "node_modules/gamma": {"version": "3.0.0"},
            }
        }
        original_deps = dict(package_lock["packages"][""]["dependencies"])
        bom = dependency_sbom.build_bom(pin_lock, package_lock, "0.1.0")
        self.assertEqual(package_lock["packages"][""]["dependencies"], original_deps)
        root_dep = next(d for d in bom["dependencies"] if d["ref"] == "pkg:generic/basalt@0.1.0")
        self.assertEqual(len(root_dep["dependsOn"]), 3)

    def test_equilibrium_warnings_zero_traders_does_not_divide_by_zero(self):
        row = {
            "idle": "0.1",
            "paired": "0.5",
            "max_deviation": "0.2",
            "top_share": "0.9",
            "leader_side_share": "0.3",
            "traders": "0",
            "marked_samples": "5",
            "last_mark": "100",
            "steps": "100",
            "failed_firms": "0",
        }
        self.assertEqual(equilibrium_experiment.warnings(row), "")

    def test_benchmark_wait_for_world_retries_http_exception(self):
        class FakeProcess:
            def poll(self):
                return None

        responses = [
            http.client.BadStatusLine("bad"),
            (b'{"revision": 0, "clock_mode": "PAUSED", "durable": false}', 1),
        ]

        def fake_read(_port, _path, _instance=None):
            item = responses.pop(0)
            if isinstance(item, Exception):
                raise item
            return item

        with mock.patch.object(benchmark_sandbox_http, "read", side_effect=fake_read), \
             mock.patch.object(benchmark_sandbox_http.time, "sleep"):
            status = benchmark_sandbox_http.wait_for_world(FakeProcess(), 12345)
        self.assertEqual(status["revision"], 0)

    def test_analyze_summarize_rejects_empty_trace_with_value_error(self):
        with TemporaryDirectory() as tmp:
            attempt = Path(tmp)
            with gzip.open(attempt / "trace.gz", "wb"):
                pass
            genesis = {
                "instrument_id": 9001,
                "asset_symbol": "BASALT",
                "tick_size": 1,
                "issued_assets": 10,
                "buyer_fee_bps": 0,
                "fee_recipient_participant_id": 0,
                "allocations": [[1, 100, 10]],
                "additional_instruments": [],
                "companies": [[1, "Co", "Sec", 9001, 10]],
                "participants": [[1, 1, 0, 10, 10, 0, 9001, 1000, 1, 0, 0, 1, False]],
                "economy": {"household": 1, "period_steps": 30, "publication_steps": 2, "firms": [[1, 1, 0, 10, 10, 10, 1, 1, 0]]},
            }
            marker = {"worker": {"sample": 1}, "result": {"kind": "end"}}
            inspection = Inspection("complete", 0, marker=marker, completed=attempt, genesis=genesis)
            with self.assertRaisesRegex(ValueError, "no terminal record"):
                summarize(inspection, 12, False)


if __name__ == "__main__":
    unittest.main()
