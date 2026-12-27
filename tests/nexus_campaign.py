"""Exercise the paired study runner and independent verification with real Chronos workers."""
from copy import deepcopy
import csv
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from scripts.nexus_campaign import campaign, digest, load, valid_plan
from scripts.nexus_report import check, report, write_csv
from scripts.nexus_pair import comparison


class CampaignTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.a = load(ROOT / "experiments/chronos/race.json")
        cls.b = load(ROOT / "experiments/chronos/halt.json")
        cls.result = campaign(worker, cls.a, cls.b, 7, 4, "ties", 2)

    def test_original_plan_limits_are_checked_before_trial_overrides(self):
        bounds = {"trace_limit":4096,"max_events":2000000,
                  **{name+"_seed":2**64-1 for name in ("tie","strategy","economy","latency")}}
        with patch("scripts.nexus_campaign.run_one") as invoke:
            for field,maximum in bounds.items():
                plan = deepcopy(self.a)
                target = plan["config"] if field.endswith("_seed") else plan
                for value in (0,maximum):
                    target[field] = value
                    valid_plan(plan)
                for value in (-1,maximum+1,False,1.0,"1",None):
                    target[field] = value
                    with self.subTest(field=field,value=value), self.assertRaisesRegex(ValueError,field):
                        campaign(worker,self.a,plan,7,1,"all",1)
            invoke.assert_not_called()

    def test_loader_rejects_signed_zero_before_normalization(self):
        with tempfile.TemporaryDirectory() as directory:
            plan = Path(directory)/"plan.json"
            plan.write_text('{"schema":1,"config":{"version":1,"tie_seed":-0},"until_ns":"1"}')
            with self.assertRaisesRegex(ValueError,"unsigned"):
                load(plan)

    def test_parallel_matches_serial(self):
        record = json.loads(json.dumps(self.result))
        result = check(record, second, jobs=1)
        self.assertEqual([row["seed"] for row in result["rows"]], [7, 8, 9, 10])
        self.assertEqual(result["baseline"]["config"]["tie_seed"], 42)
        for row in result["rows"]:
            self.assertEqual(row["baseline"]["summary"]["trades"], 1)
            self.assertEqual(row["current"]["summary"]["trades"], 0)
            self.assertEqual(row["current"]["summary"]["rejected"], 2)
        self.assertIn("| trades | 4 | 0 | -1.000 | -1 | 0 | 4 | 0 |", list(report(record)))

    def test_rejects_tampering(self):
        changed = deepcopy(self.result)
        changed["result"]["rows"][1]["current"]["summary"]["trades"] += 1
        with self.assertRaisesRegex(ValueError, "checksum"):
            check(changed)

    def test_host_independent_identity(self):
        changed = deepcopy(self.result)
        changed["host"]["median_trial_ns"] += 1
        self.assertEqual(check(changed), self.result["result"])

    def test_invalid_resealed_records(self):
        for key,value in [("mode","unknown"),("schema",True),("until_ns","01"),("seed",False),("trades",-1)]:
            with self.subTest(key=key):
                data = deepcopy(self.result)
                result = data["result"]
                row = result["rows"][0]
                target = {"seed":row,"until_ns":result["current"],"trades":row["current"]["summary"]}
                target.get(key,result)[key] = value
                data["sha256"] = digest(result)
                with self.assertRaises(ValueError):
                    check(data)

    def test_resume_changed_range_and_reject_corruption(self):
        with tempfile.TemporaryDirectory() as directory:
            cache = Path(directory)
            campaign(worker,self.a,self.b,7,2,"ties",2,cache)
            extended = campaign(worker,self.a,self.b,7,4,"ties",3,cache)
            self.assertEqual(extended["host"]["reused"],4)
            self.assertEqual(extended["sha256"],self.result["sha256"])
            repeated = campaign(worker,self.a,self.b,7,4,"ties",1,cache)
            self.assertEqual(repeated["host"]["reused"],8)
            self.assertIsNone(repeated["host"]["median_trial_ns"])
            different = campaign(worker,self.a,self.b,7,1,"all",1,cache)
            self.assertEqual(different["host"]["reused"],0)
            for path in cache.glob("*.json"):
                data = json.loads(path.read_bytes())
                data["result"]["events"] += 1
                path.write_text(json.dumps(data))
            with self.assertRaisesRegex(ValueError,"Invalid cached trial"):
                campaign(worker,self.a,self.b,7,1,"ties",1,cache)
            self.assertEqual(campaign(worker,self.a,self.b,7,4,"ties",2)["sha256"],self.result["sha256"])

    def test_changed_worker_cannot_publish_under_old_build_key(self):
        with tempfile.TemporaryDirectory() as directory:
            cache = Path(directory)/"trials"
            executable = Path(directory)/"worker"
            executable.write_bytes(b"original")
            trial = self.result["result"]["rows"][0]["baseline"]

            def replace_build(*_):
                executable.write_bytes(b"replacement")
                return trial,1

            with patch("scripts.nexus_campaign.run_one",side_effect=replace_build):
                with self.assertRaisesRegex(ValueError,"Worker binary changed"):
                    campaign(executable,self.a,self.a,7,1,"ties",1,cache)
            self.assertEqual(list(cache.glob("*.json")),[])
            executable.write_bytes(b"original")
            with patch("scripts.nexus_campaign.run_one",return_value=(trial,1)) as invoke:
                retried = campaign(executable,self.a,self.a,7,1,"ties",1,cache)
            invoke.assert_called_once()
            self.assertEqual(retried["host"]["reused"],1)

    def test_desktop_export_replays_only_the_requested_seed(self):
        pair = comparison(self.result,second,8)
        self.assertEqual(pair["format"],"basalt-comparison-1")
        for side in ("baseline","current"):
            self.assertEqual(pair[side]["checkpoint"]["config"]["tie_seed"],8)
            self.assertEqual(pair[side]["checkpoint"]["sha256"],self.result["result"]["rows"][1][side]["digest"])
        with self.assertRaisesRegex(ValueError,"outside"):
            comparison(self.result,worker,4)

    def test_paired_export(self):
        data = check(self.result)
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder)/"results.csv"
            write_csv(data,path)
            with path.open(newline="") as stream:
                rows = list(csv.DictReader(stream))
            self.assertEqual([r["seed"] for r in rows],["7","8","9","10"])
            self.assertEqual(rows[0]["current_sha256"],data["rows"][0]["current"]["digest"])
            self.assertEqual(rows[0]["trades_change"],"-1")
            self.assertEqual(rows[0]["rejected_change"],"2")
            with self.assertRaises(FileExistsError):
                write_csv(data,path)

    def test_rechecks_both_arms_before_export(self):
        data = deepcopy(self.result)
        data["result"]["rows"][0]["current"]["summary"]["trades"] += 1
        data["sha256"] = digest(data["result"])
        with self.assertRaisesRegex(ValueError,"reproduce current"):
            comparison(data,second,7)

    def test_fails_on_partial_trial(self):
        with self.assertRaisesRegex(RuntimeError, "Incomplete"):
            campaign(worker, self.a, {**self.b, "max_events": 10}, 0, 1, "all", 1)

    def test_early_failure_bounds_future_dispatch(self):
        with patch("scripts.nexus_campaign.run_one",side_effect=RuntimeError("interrupted")) as invoke:
            with self.assertRaisesRegex(RuntimeError,"interrupted"):
                campaign(worker,self.a,self.b,0,1024,"ties",2)
            self.assertLessEqual(invoke.call_count,4)

    def test_bounds(self):
        for args in [(0, 0, "ties", 1), (0, 1025, "ties", 1), (2**53-1, 2, "all", 1),
                     (0, 1, "ties", 9), (-1, 1, "ties", 1), (0, 1, "unknown", 1)]:
            with self.subTest(args=args), self.assertRaises(ValueError):
                campaign(worker, self.a, self.b, *args)
        with self.assertRaisesRegex(ValueError, "Horizons"):
            campaign(worker, self.a, {**self.b, "until_ns": "999"}, 0, 1, "all", 1)


if __name__ == "__main__":
    worker = Path(sys.argv[1])
    second = Path(sys.argv[2]) if len(sys.argv) > 2 else worker
    unittest.main(argv=sys.argv[:1])
