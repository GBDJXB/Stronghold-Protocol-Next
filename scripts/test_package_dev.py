"""Synthetic checks for scripts/package_dev.py. Run: python -X utf8 -m unittest scripts/test_package_dev.py"""
import _winapi
import argparse
import json
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import package_dev as pd  # noqa: E402

DEV, ACC, OLD = "aaaaaaaaaaaa", "bbbbbbbbbbbb", "cccccccccccc"


def write(dir_: Path, name: str, text: str) -> Path:
    path = dir_ / name
    path.write_text(text, encoding="utf-8")
    return path


def frame(category, special_view=None, reason="r", **fields):
    d = {"category": category, "special_view": special_view, "reason": reason}
    for f in pd.FIELDS:
        d[f] = {"value": fields.get(f), "status": "x", "reason": "x", "raw_text": "", "confidence": 1.0}
    return d


class RegistryTest(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())
        self.split = pd.Split.load(write(self.tmp, "split.json", json.dumps(
            {"development": [DEV], "acceptance": [ACC], "former_acceptance": [OLD]})))

    def test_development_run_on_acceptance_package_is_refused(self):
        with self.assertRaisesRegex(pd.Refused, "acceptance package"):
            self.split.check(ACC, "development")

    def test_unregistered_package_is_refused_for_either_purpose(self):
        for purpose in ("development", "acceptance"):
            with self.assertRaisesRegex(pd.Refused, "not registered"):
                self.split.check("dddddddddddd", purpose)

    def test_development_package_cannot_be_scored_as_acceptance(self):
        with self.assertRaisesRegex(pd.Refused, "registered for development"):
            self.split.check(DEV, "acceptance")

    def test_allowed_combinations(self):
        self.split.check(DEV, "development")
        self.split.check(OLD, "development")
        self.split.check(ACC, "acceptance")

    def test_package_listed_in_both_groups_is_rejected(self):
        with self.assertRaisesRegex(pd.Refused, "both"):
            pd.Split.load(write(self.tmp, "both.json", json.dumps({"development": [DEV], "acceptance": [DEV]})))

    def test_cli_refuses_before_touching_frames(self):
        out = self.tmp / "out"
        rc = pd.main(["--split", str(self.tmp / "split.json"), "--packages", str(self.tmp / "missing"),
                      "sheets", f"arkocr-20261217T084241Z-{ACC}", "--purpose", "development", "--out", str(out)])
        self.assertEqual(rc, 2)
        self.assertFalse(out.exists())

    def test_acceptance_run_needs_clean_checkout_and_its_own_build(self):
        pkg = self.tmp / "pk" / f"arkocr-20261217T084241Z-{ACC}"
        (pkg / "frames").mkdir(parents=True)
        write(pkg, "manifest.json", json.dumps({"frame_count": 0}))
        exe = write(self.tmp, "other.exe", "")
        base = ["--split", str(self.tmp / "split.json"), "--packages", str(self.tmp / "pk"), "analyze", ACC,
                "--purpose", "acceptance", "--out", str(self.tmp / "o"), "--maa-root", str(self.tmp), "--exe", str(exe)]
        saved = pd.git_state
        try:
            for dirty, message in ((True, "frozen code"), (False, "built from this checkout")):
                pd.git_state = lambda d=dirty: {"head": "0" * 40, "dirty": d}
                with self.subTest(dirty=dirty), self.assertRaisesRegex(pd.Refused, message):
                    pd.cmd_analyze(pd.build_parser().parse_args(base))
        finally:
            pd.git_state = saved
        self.assertFalse((self.tmp / "o").exists())

    def test_disconnected_material_drive_is_refused_not_skipped(self):
        packages, target = self.tmp / "pk", self.tmp / "drive"
        packages.mkdir()
        target.mkdir()
        _winapi.CreateJunction(str(target), str(packages / f"arkocr-20261217T084241Z-{DEV}"))
        target.rmdir()
        args = argparse.Namespace(split=self.tmp / "split.json", packages=packages, wgc_dataset=[])
        with self.assertRaisesRegex(pd.Refused, "not connected"):
            pd.package_dir(packages, DEV)
        with self.assertRaisesRegex(pd.Refused, "not connected"):
            pd.regress_jobs(args)

    def test_package_key_accepts_full_id_or_key_only(self):
        self.assertEqual(pd.package_key(f"arkocr-20261217T081203Z-{DEV}"), DEV)
        self.assertEqual(pd.package_key(DEV), DEV)
        with self.assertRaises(pd.Refused):
            pd.package_key("arkocr-x-" + DEV)


class LabelsTest(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())

    def labels(self, rows, count):
        return pd.parse_labels(write(self.tmp, "labels.tsv", "# header\n" + "\n".join(rows) + "\n"), count)

    def test_ranges_expand_to_frames(self):
        key, labels = self.labels([f"{DEV}\t1\tout_of_game\tmenu", f"{DEV}\t2-4\tordinary_rest\trest\t\t7\t12"], 4)
        self.assertEqual(key, DEV)
        self.assertEqual(labels[3], pd.Label("ordinary_rest", "rest", "", "7", "12"))

    def test_gaps_overlaps_and_bad_values_are_rejected(self):
        cases = {
            "unlabelled": [f"{DEV}\t1\tunknown\tx"],
            "twice": [f"{DEV}\t1-2\tunknown\tx", f"{DEV}\t2\tunknown\tx"],
            "bad frames": [f"{DEV}\t1-2\tordinary\tx"],
            "digits": [f"{DEV}\t1-2\tordinary_rest\tx\t\t?7"],
            "one package": [f"{DEV}\t1\tunknown\tx", f"{ACC}\t2\tunknown\tx"],
        }
        for message, rows in cases.items():
            with self.subTest(message), self.assertRaisesRegex(pd.Refused, message):
                self.labels(rows, 2)


class ScoreTest(unittest.TestCase):
    def test_outcomes_and_field_checks(self):
        L = pd.Label
        labels = {
            1: L("ordinary_rest", "rest", "", "7", "12"),
            2: L("ordinary_rest", "rest", "", "7", "12"),
            3: L("special:covenant_overlay", "covenant", "", "", ""),
            4: L("unknown", "loading", "", "", ""),
            5: L("contract_gap", "panorama", "", "", ""),
            6: L("ordinary_combat", "combat", "", "8", ""),
            7: L("ordinary_rest", "rest", "", "8", ""),
        }
        outputs = {
            1: frame("ordinary_in_game", round=7, funds=12, stage="rest"),
            2: frame("ordinary_in_game", round=7, funds=13, stage="rest"),
            3: frame("unknown", reason="no_text"),
            4: frame("ordinary_in_game", reason="leak", stage="combat"),
            5: frame("ordinary_in_game", stage="combat"),
            6: frame("ordinary_in_game", round=8, stage="rest"),
            7: frame("ordinary_in_game", round=8, funds=3, stage="rest"),
        }
        r = pd.score(labels, outputs)
        self.assertEqual(r["table"]["ordinary_rest"], {"right": 3})
        self.assertEqual(r["table"]["special:covenant_overlay"], {"rejected": 1})
        self.assertEqual(r["table"]["unknown"], {"WRONG": 1})
        self.assertEqual(r["table"]["contract_gap"], {"gap:ordinary": 1})
        self.assertIn(["WRONG", "unknown", "loading", "ordinary", "leak", [4]], r["mistakes"])
        self.assertEqual(sorted(r["field_disagreements"]),
                         [(2, "funds", 13, "12"), (6, "stage", "rest", "ordinary_combat"), (7, "funds", 3, "unlabelled")])


class RegressTest(unittest.TestCase):
    def test_compare_pair_reports_screen_and_field_changes(self):
        old = frame("special_in_game", "role_skill_overlay", "heading")
        new = frame("unknown", None, "insufficient", remaining_time=111)
        self.assertEqual(pd.compare_pair(old, new), [
            ("screen", "special_in_game", "role_skill_overlay", "heading", "->", "unknown", None, "insufficient"),
            ("remaining_time", "gained", None, 111)])
        self.assertEqual(pd.compare_pair(old, None), [("FAILED RUN",)])
        self.assertEqual(pd.compare_pair(old, dict(old)), [])

    def test_compare_pair_reports_damage_share_changes_only_when_rows_differ(self):
        before_v19 = frame("ordinary_in_game")
        rows = [{"percent": 27}, {"percent": 20}]
        self.assertEqual(pd.compare_pair(before_v19, before_v19 | {"damage_share": []}), [])
        self.assertEqual(pd.compare_pair(before_v19, before_v19 | {"damage_share": rows}), [("damage_share",)])


if __name__ == "__main__":
    unittest.main()
