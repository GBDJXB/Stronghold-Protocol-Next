"""Checks of the observe command that never capture a window. Run after a build:
python -X utf8 -m unittest scripts/test_observe_cli.py

The run with models needs STRONGHOLD_MAA_ROOT and is skipped without it. It passes a window handle that cannot
exist, so it stays clear of a running game."""
import json
import os
import signal
import subprocess
import tempfile
import threading
import unittest
from pathlib import Path

EXE = Path(__file__).resolve().parent.parent / "build/x64/Release/stronghold-capture.exe"
MAA_ROOT = os.environ.get("STRONGHOLD_MAA_ROOT")
NO_WINDOW = "0x1"


class ObserveCliTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)

    def assert_refused(self, code, *args):
        result = subprocess.run([EXE, "observe", *args], capture_output=True, encoding="utf-8", timeout=30)
        self.assertEqual(result.returncode, 2, result.stdout)
        lines = result.stdout.splitlines()
        self.assertEqual(len(lines), 1, "a refused run must not start")
        self.assertEqual(json.loads(lines[0])["error"]["code"], code)

    def test_missing_repeated_and_unknown_options_are_refused(self):
        output = ["--output", str(self.root)]
        maa = ["--maa-root", str(self.root)]
        for args in ([], output, maa, [*output, *output, *maa], [*output, *maa, "--hwnd"],
                     [*output, *maa, "--hwnd", "x"], [*output, *maa, "--interval", "1"]):
            with self.subTest(args=args):
                self.assert_refused("invalid_argument", *args)

    def test_missing_model_ends_the_run_before_it_starts(self):
        self.assert_refused("recognition_model", "--output", str(self.root / "out"), "--maa-root",
                            str(self.root / "missing"), "--hwnd", NO_WINDOW)

    def test_unusable_output_ends_the_run_before_it_starts(self):
        blocked = self.root / "file"
        blocked.write_text("not a directory", encoding="utf-8")
        self.assert_refused("archive_directory", "--output", str(blocked), "--maa-root", str(self.root),
                            "--hwnd", NO_WINDOW)

    @unittest.skipUnless(MAA_ROOT, "STRONGHOLD_MAA_ROOT is not set")
    def test_missing_window_is_reported_once_and_a_break_stops_the_run(self):
        # Ctrl+Break is the only console event that can be sent to one process group.
        process = subprocess.Popen(
            [EXE, "observe", "--output", str(self.root / "out"), "--maa-root", MAA_ROOT, "--hwnd", NO_WINDOW],
            stdout=subprocess.PIPE, encoding="utf-8", creationflags=subprocess.CREATE_NEW_PROCESS_GROUP)
        self.addCleanup(process.stdout.close)
        watchdog = threading.Timer(60, process.kill)
        watchdog.start()
        self.addCleanup(watchdog.cancel)
        started = json.loads(process.stdout.readline())
        self.assertEqual(started["type"], "started")
        unavailable = json.loads(process.stdout.readline())
        self.assertEqual((unavailable["type"], unavailable["failures"], unavailable["error"]["code"]),
                         ("capture_unavailable", 3, "window_closed"))
        process.send_signal(signal.CTRL_BREAK_EVENT)
        self.assertEqual(process.stdout.read(), "")
        self.assertEqual(process.wait(30), 0)
        self.assertEqual(list((self.root / "out").iterdir()), [])


if __name__ == "__main__":
    unittest.main()
