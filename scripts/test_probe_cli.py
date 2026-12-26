"""Verify the manifest and refusal paths without a usable model directory.

Run after a build on Windows with python -X utf8 -m unittest scripts/test_probe_cli.py.
"""

import json
import os
import subprocess
import tempfile
import unittest
from pathlib import Path


EXE = Path(__file__).resolve().parent.parent / "build/x64/Release/stronghold-probe.exe"


class ProbeCliTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.output = self.root / "output"
        self.args = [
            "--mode", "swipe",
            "--output", str(self.output),
            "--maa-root", str(self.root / "absent-models"),
        ]

    def assert_refused(self, code, args):
        result = subprocess.run(
            [EXE, *args], cwd=self.root, stdin=subprocess.DEVNULL, capture_output=True,
            encoding="utf-8", timeout=30, env={**os.environ, "__COMPAT_LAYER": "RunAsInvoker"},
        )
        self.assertEqual(result.returncode, 2, result.stdout + result.stderr)
        lines = result.stdout.splitlines()
        self.assertEqual(len(lines), 1, result.stdout)
        error = json.loads(lines[0])
        self.assertIs(error["ok"], False)
        self.assertEqual(error["error"]["code"], code)
        self.assertFalse((self.root / "relative-output").exists())

    def test_executable_requests_elevation(self):
        self.assertIn(b"requireAdministrator", EXE.read_bytes())

    def test_invalid_options(self):
        cases = [
            ["--mode", "swipe"], [*self.args, "--mode", "hover"],
            [*self.args, "--unknown", "1"], [*self.args, "--stop-after-moves"],
            [*self.args, "--stop-after-moves", "-1"],
            ["--mode", "hover", *self.args[2:], "--stop-after-moves", "0"],
        ]
        for args in cases:
            with self.subTest(args=args):
                self.assert_refused("invalid_argument", args)
                self.assertFalse(self.output.exists())

    def test_relative_paths(self):
        for index, path in [(3, "relative-output"), (5, "relative-models")]:
            with self.subTest(path=path):
                args = self.args.copy()
                args[index] = path
                self.assert_refused("invalid_argument", args)
                self.assertFalse(self.output.exists())

    def test_existing_output(self):
        self.output.mkdir()
        existing = self.output / "existing"
        existing.write_text("preserve", encoding="utf-8")
        self.assert_refused("output_exists", self.args)
        self.assertEqual(list(self.output.iterdir()), [existing])
        self.assertEqual(existing.read_text(encoding="utf-8"), "preserve")

    def test_missing_model(self):
        self.assert_refused("recognition_model", self.args)
        self.assertFalse(self.output.exists())


if __name__ == "__main__":
    unittest.main()
