"""Synthetic checks for scripts/pointer_check.py. Run: python -X utf8 -m unittest scripts/test_pointer_check.py"""
import contextlib
import functools
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw

sys.path.insert(0, str(Path(__file__).resolve().parent))
import pointer_check as pc  # noqa: E402

POINTS = [(1370, 132), (550, 132), (540, 100), (1380, 160)]
HAND = [(0, 0), (14, 10), (40, 34), (62, 40), (74, 60), (66, 84), (38, 80), (18, 56), (6, 26)]


@functools.cache
def background(width, height):
    """Covenant rings on a textured dark bar."""
    scale = width / 1920
    pixels = np.full((height, width, 3), 40, dtype=np.uint8)
    # The script reads only the top of a capture. A plain rest keeps the images quick to write.
    top = pixels[:round(320 * scale)]
    top[:] = np.random.default_rng(7).integers(20, 60, top.shape, dtype=np.uint8)
    image = Image.fromarray(pixels)
    draw = ImageDraw.Draw(image)
    for center in range(570, 1400, 120):
        box = [(center - 38) * scale, 94 * scale, (center + 38) * scale, 170 * scale]
        draw.ellipse(box, outline=(0, 255, 195), width=round(5 * scale))
    return image


class Probe:
    """Writes a session the way stronghold-probe does. drawn maps a client point to the drawn fingertip."""

    def __init__(self, directory, mode, width=1920, drawn=lambda point: point, visible=True, height=None):
        self.directory, self.width = Path(directory), width
        self.height = width * 9 // 16 if height is None else height
        self.scale, self.drawn, self.visible = width / 1920, drawn, visible
        self.empty = background(self.width, self.height)
        self.events = [{"type": "started", "mode": mode, "window": {"client_rect": {
            "left": 10, "top": 20, "width": self.width, "height": self.height}}}]
        self.count = 0

    def client(self, point):
        return tuple(int((v * self.width + 960) // 1920) for v in point)

    def capture(self, kind, at, moved=False, bar=570.0):
        self.count += 1
        name = f"c{self.count}"
        image = self.empty.copy()
        if self.visible:
            tip = self.drawn(at)
            ImageDraw.Draw(image).polygon(
                [(tip[0] + x * self.scale, tip[1] + y * self.scale) for x, y in HAND], fill=(245, 245, 245))
        folder = self.directory / "captures" / name
        folder.mkdir(parents=True)
        image.save(folder / "raw.png", compress_level=1)
        cursor = {"x": 10 + at[0], "y": 20 + at[1]}
        event = {"type": kind, "capture": f"C:\\elsewhere\\captures\\{name}", "cursor_before": cursor,
                 "cursor_after": {"x": 5, "y": 5} if moved else cursor}
        if kind == "frame":
            event["record_id"] = name
            states = self.directory / "states"
            states.mkdir(exist_ok=True)
            (states / f"{name}.json").write_text(json.dumps({"covenant_bar": {"lattice_x": bar}}), encoding="utf-8")
        self.events.append(event)

    def hover(self, index, **capture):
        at = self.client(POINTS[index])
        self.events.append({"type": "hover", "index": index + 1, "outcome": "applied",
                            "point": {"x": at[0], "y": at[1]}})
        self.capture("frame", at, **capture)

    def swipe(self, start, end, applied, resting=None, press="applied"):
        point = lambda p: {"x": p[0], "y": p[1]}  # noqa: E731
        start, end = self.client(start), self.client(end)
        applied = applied and self.client(applied)
        self.events.append({"type": "swipe", "path": {"start": point(start), "end": point(end)},
                            "trace": {"press": press, "last_applied_point": applied and point(applied)}})
        return resting or applied or start

    def save(self):
        self.directory.mkdir(parents=True, exist_ok=True)
        text = "".join(json.dumps(event) + "\n" for event in self.events)
        (self.directory / "probe.jsonl").write_text(text, encoding="utf-8")
        return str(self.directory)


class PointerCheckTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)

    def run_check(self, *arguments):
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            code = pc.main(list(arguments))
        return code, json.loads(output.getvalue())

    def hover_session(self, name="hover", rounds=2, **options):
        probe = Probe(self.root / name, "hover", **options)
        for _ in range(rounds):
            for index in range(4):
                probe.hover(index)
        return probe

    def test_constant_offset_is_measured_at_each_client_size(self):
        for width in (1920, 2560, 1440):
            with self.subTest(width=width):
                probe = self.hover_session(f"w{width}", width=width, drawn=lambda p: (p[0] + 4, p[1] - 3))
                code, result = self.run_check("hover", probe.save())
                self.assertEqual((code, result["failures"], len(result["samples"])), (0, [], 8))
                for value, expected in zip(result["offset"], (4, -3)):
                    self.assertAlmostEqual(value, expected * 1920 / width, delta=1)
                self.assertLessEqual(result["largest_displacement_error"], 1.5)

    def test_wrong_scale_and_large_offset_fail(self):
        cases = {
            "displacement": lambda p: (round(p[0] * 1.005), p[1]),
            "fingertip": lambda p: (p[0] + 9, p[1]),
        }
        for message, drawn in cases.items():
            with self.subTest(message=message):
                code, result = self.run_check("hover", self.hover_session(message, drawn=drawn).save())
                self.assertEqual(code, 1)
                self.assertTrue(any(message in failure for failure in result["failures"]), result["failures"])

    def test_invisible_cursor_gives_no_coordinates(self):
        code, result = self.run_check("hover", self.hover_session(visible=False).save())
        self.assertEqual(code, 2)
        self.assertIn("no cursor shape", result["error"])
        self.assertNotIn("samples", result)

    def test_cursor_missing_in_one_capture_fails(self):
        probe = self.hover_session()
        probe.visible = False
        probe.hover(0)
        code, result = self.run_check("hover", probe.save())
        self.assertEqual(code, 1)
        self.assertIsNone(result["samples"][-1]["tip"])
        self.assertIsNone(result["offset"])

    def test_captures_with_a_moved_pointer_are_not_used(self):
        probe = self.hover_session(rounds=1)
        for index in range(4):
            probe.hover(index, moved=index == 2)
        code, result = self.run_check("hover", probe.save())
        self.assertEqual((code, result["pointer_moved_by_user"], len(result["samples"])), (1, 1, 7))
        self.assertEqual(result["failures"], ["point 3 has 1 usable hovers, 2 are required"])

    def test_moved_covenant_bar_fails(self):
        probe = self.hover_session()
        probe.hover(0, bar=573.0)
        code, result = self.run_check("hover", probe.save())
        self.assertEqual((code, result["bar_shift"]), (1, 3.0))

    def test_swipe_end_stop_and_press_only(self):
        drawn = lambda p: (p[0] + 4, p[1] - 3)  # noqa: E731
        hover = self.hover_session(drawn=drawn).save()
        probe = Probe(self.root / "swipe", "swipe", drawn=drawn)
        right, left = POINTS[0], POINTS[1]
        probe.capture("frame", (900, 500))
        probe.swipe(right, left, None, press="not_applied")
        probe.capture("frame", right)
        probe.capture("frame", probe.swipe(right, left, left))
        probe.capture("evidence", probe.swipe(left, right, (755, 132)))
        probe.capture("evidence", probe.swipe(right, left, None))
        probe.events.append({"type": "evidence", "index": 2, "error": {"code": "x", "message": "x"}})
        code, result = self.run_check("swipe", probe.save(), "--hover", hover)
        self.assertEqual((code, result["failures"]), (0, []))
        self.assertEqual([row["commanded"] for row in result["samples"]], [[550, 132], [755, 132], [1370, 132]])

    def test_swipe_with_a_wrong_cursor_or_without_captures_fails(self):
        hover = self.hover_session().save()
        probe = Probe(self.root / "swipe", "swipe", drawn=lambda p: (p[0] + 5, p[1]))
        probe.capture("frame", probe.swipe(POINTS[0], POINTS[1], POINTS[1]))
        probe.swipe(POINTS[1], POINTS[0], POINTS[0])
        code, result = self.run_check("swipe", probe.save(), "--hover", hover)
        self.assertEqual((code, len(result["failures"])), (1, 2))
        self.assertIn("5.0 from the expected point", result["failures"][0])
        self.assertEqual(result["failures"][1], "swipe 2: no usable capture")

    def test_swipe_compares_unrounded_error(self):
        hover = self.hover_session(width=1916, height=1080).save()
        probe = Probe(self.root / "swipe", "swipe", width=1916, height=1080, drawn=lambda p: (p[0] + 2, p[1]))
        probe.capture("frame", probe.swipe(POINTS[0], POINTS[1], POINTS[1]))
        code, result = self.run_check("swipe", probe.save(), "--hover", hover)
        self.assertEqual(code, 1)
        self.assertEqual(result["samples"][0]["error"], 2.0)
        self.assertIn("2.0042 from the expected point", result["failures"][0])

    def test_swipe_error_equal_to_the_limit_passes(self):
        # 7 / 1.5 - 4 / 1.5 is slightly more than 2 in floating point.
        hover = self.hover_session(width=2880, drawn=lambda p: (p[0] + 4, p[1])).save()
        probe = Probe(self.root / "swipe", "swipe", width=2880, drawn=lambda p: (p[0] + 7, p[1]))
        probe.capture("frame", probe.swipe(POINTS[0], POINTS[1], POINTS[1]))
        code, result = self.run_check("swipe", probe.save(), "--hover", hover)
        self.assertEqual((code, result["failures"], result["samples"][0]["error"]), (0, [], 2.0))

    def test_oversized_number_in_the_log_is_unusable(self):
        (self.root / "probe.jsonl").write_text('{"type": "started", "at": ' + "1" * 5000 + "}", encoding="utf-8")
        code, result = self.run_check("hover", str(self.root))
        self.assertEqual(code, 2)
        self.assertIn("line 1", result["error"])

    def test_malformed_log_events_are_unusable(self):
        client_rect = {"left": 10, "top": 20, "width": 1920, "height": 1080}
        started = {"type": "started", "mode": "hover", "window": {"client_rect": client_rect}}
        cases = [
            ([started, {"type": "frame", "record_id": "c1", "capture": "c1", "cursor_before": None}], "line 2", "frame"),
            ([started, {"type": "hover", "index": True, "outcome": "applied", "point": {"x": 1, "y": 2}}], "line 2", "hover"),
            ([[]], "line 1", "event type"),
            ([{**started, "window": {"client_rect": {**client_rect, "width": 0}}}], "line 1", "started"),
        ]
        for events, line, kind in cases:
            with self.subTest(kind=kind):
                (self.root / "probe.jsonl").write_text("\n".join(map(json.dumps, events)), encoding="utf-8")
                code, result = self.run_check("hover", str(self.root))
                self.assertEqual(code, 2)
                self.assertIn(line, result["error"])
                self.assertIn(kind, result["error"])

    def test_missing_lattice_x_is_unusable(self):
        probe = self.hover_session()
        state = probe.directory / "states" / "c1.json"
        state.write_text('{"covenant_bar": {}}', encoding="utf-8")
        code, result = self.run_check("hover", probe.save())
        self.assertEqual(code, 2)
        self.assertIn("covenant_bar.lattice_x", result["error"])

    def test_unusable_sessions(self):
        hover = self.hover_session().save()
        small = self.hover_session("small", width=1440)
        small.events[0]["mode"] = "swipe"
        empty = Probe(self.root / "empty", "swipe").save()
        cases = [
            ("cannot read probe.jsonl", ["hover", str(self.root / "absent")]),
            ("not a hover session", ["hover", empty]),
            ("not a swipe session", ["swipe", hover, "--hover", hover]),
            ("different client sizes", ["swipe", small.save(), "--hover", hover]),
            ("no swipe that pressed", ["swipe", empty, "--hover", hover]),
        ]
        for message, arguments in cases:
            with self.subTest(message=message):
                code, result = self.run_check(*arguments)
                self.assertEqual(code, 2)
                self.assertIn(message, result["error"])


if __name__ == "__main__":
    unittest.main()
