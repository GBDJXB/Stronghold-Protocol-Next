"""Compare the cursor that the game draws with the points that stronghold-probe commanded.

    python -X utf8 scripts/pointer_check.py hover <hover session>
    python -X utf8 scripts/pointer_check.py swipe <swipe session> --hover <hover session>

A session is the --output directory of one probe run. The cursor template comes from the hover
session itself, so no game image is stored in the repository. Distances are 1920x1080 reference
pixels. The result is one JSON object on standard output. Exit code: 0 passed, 1 failed,
2 the session cannot be checked. Limits and their reasons: docs/swipe-live-test.md.
"""
from __future__ import annotations

import argparse
import dataclasses
import itertools
import json
import math
import sys
from pathlib import Path

import numpy as np
from PIL import Image

MAX_DISPLACEMENT_ERROR = 2.0
MAX_OFFSET = 8.0
MAX_BAR_SHIFT = 1.0
HOVERS_PER_POINT = 2
CAPTURES_PER_ACTION = 3
# Recorded frames: 0-11.6 with the cursor, 49.9-70.5 without it.
MAX_MATCH_ERROR = 25.0
MIN_RUNNER_UP_GAP = 15.0
# The adapter accepts the same distance between the commanded and the reported position.
CURSOR_TOLERANCE_PX = 2

SEARCH = (440, 60, 1500, 205)  # possible fingertip positions: left, top, right, bottom
TEMPLATE_BEFORE, TEMPLATE_AFTER = 30, 110
SAMPLED_PIXELS = 400
COARSE_PIXELS = 40
CANDIDATES = 300


class Unusable(Exception):
    """The session cannot be checked. The message says why."""


POINT = {"x": int, "y": int}
MAYBE_POINT = (POINT, type(None))
CAPTURE_FIELDS = {"capture": str, "cursor_before": MAYBE_POINT, "cursor_after": MAYBE_POINT}
EVENT_FIELDS = {
    "started": {"mode": str, "window": {"client_rect": dict.fromkeys(("left", "top", "width", "height"), int)}},
    "hover": {"index": int, "outcome": str, "point": POINT},
    "swipe": {"path": {"start": POINT}, "trace": {"press": str, "last_applied_point": MAYBE_POINT}},
    "frame": {**CAPTURE_FIELDS, "record_id": str},
    "evidence": (CAPTURE_FIELDS, {"error": dict}),
}


def matches(value, shape) -> bool:
    if isinstance(shape, dict):
        return type(value) is dict and all(key in value and matches(value[key], field) for key, field in shape.items())
    if isinstance(shape, tuple):
        return any(matches(value, option) for option in shape)
    return type(value) is shape


def exceeds(value: float, limit: float) -> bool:
    """Scaled pixel distances carry float noise, and a value equal to the limit passes."""
    return value > limit + 1e-9


@dataclasses.dataclass
class Sample:
    """One capture taken while the cursor should rest on a commanded client point."""
    capture: Path
    target: tuple[int, int]
    action: int  # index of the hover or swipe that placed the cursor
    point: int = 0  # 1-based hover point


@dataclasses.dataclass
class Template:
    offsets: np.ndarray  # (n, 2) x, y from the fingertip, in client pixels
    colors: np.ndarray


@dataclasses.dataclass
class Match:
    tip: tuple[int, int]
    error: float
    runner_up: float

    @property
    def found(self) -> bool:
        return self.error <= MAX_MATCH_ERROR and self.runner_up - self.error >= MIN_RUNNER_UP_GAP


class Session:
    def __init__(self, directory: Path):
        self.directory = directory
        try:
            lines = (directory / "probe.jsonl").read_text(encoding="utf-8").splitlines()
        except (OSError, ValueError) as error:
            raise Unusable(f"cannot read probe.jsonl in {directory}: {error}") from error
        self.events = []
        for number, line in enumerate(lines, 1):
            where = f"{directory}/probe.jsonl line {number}"
            try:
                event = json.loads(line)
            except ValueError as error:
                raise Unusable(f"{where}: invalid JSON (unknown event type): {error}") from error
            if not matches(event, {"type": str}):
                raise Unusable(f"{where}: expected an object with a string event type")
            kind = event["type"]
            shape = EVENT_FIELDS.get(kind, {})
            if kind == "evidence":
                # A line with a capture will be read as capture evidence.
                shape = shape[0 if "capture" in event else 1]
            if not matches(event, shape):
                raise Unusable(f"{where}: invalid {kind} event fields")
            if kind == "started":
                rect = event["window"]["client_rect"]
                if rect["width"] <= 0 or rect["height"] <= 0:
                    raise Unusable(f"{where}: invalid started event client size")
            self.events.append(event)
        if not self.events or self.events[0]["type"] != "started":
            raise Unusable(f"{directory} has no started event")
        self.mode = self.events[0]["mode"]
        rect = self.events[0]["window"]["client_rect"]
        self.left, self.top, self.width, self.height = (rect[k] for k in ("left", "top", "width", "height"))
        self.scale = self.width / 1920

    def capture(self, event: dict) -> Path:
        # The logged path is absolute. Use its name, so that a copied session still works.
        return self.directory / "captures" / event["capture"].replace("\\", "/").rsplit("/", 1)[-1] / "raw.png"

    def pointer_stayed(self, event: dict, target: tuple[int, int]) -> bool:
        expected = (self.left + target[0], self.top + target[1])
        return all(cursor and abs(cursor["x"] - expected[0]) <= CURSOR_TOLERANCE_PX and
                   abs(cursor["y"] - expected[1]) <= CURSOR_TOLERANCE_PX
                   for cursor in (event["cursor_before"], event["cursor_after"]))

    def image(self, path: Path) -> np.ndarray:
        try:
            with Image.open(path) as image:
                pixels = np.asarray(image.convert("RGB"))
        except OSError as error:
            raise Unusable(f"cannot read {path}: {error}") from error
        if pixels.shape[:2] != (self.height, self.width):
            raise Unusable(f"{path} does not have the client size {self.width}x{self.height}")
        # The search area plus the largest template.
        return pixels[:round((SEARCH[3] + TEMPLATE_AFTER) * self.scale)].astype(np.int16)


def xy(point: dict) -> tuple[int, int]:
    return point["x"], point["y"]


def hover_samples(session: Session) -> tuple[list[Sample], int]:
    samples, moved, current, action = [], 0, None, 0
    for event in session.events:
        if event["type"] == "hover":
            action += 1
            current = event if event["outcome"] == "applied" else None
        elif event["type"] in ("frame", "evidence") and current and "capture" in event:
            target = xy(current["point"])
            if session.pointer_stayed(event, target):
                samples.append(Sample(session.capture(event), target, action, current["index"]))
            else:
                moved += 1
    return first_captures(samples), moved


def first_captures(samples: list[Sample]) -> list[Sample]:
    """An idle session keeps capturing, so check only the first captures after each action."""
    groups = itertools.groupby(samples, key=lambda sample: sample.action)
    return [sample for _, group in groups for sample in itertools.islice(group, CAPTURES_PER_ACTION)]


def swipe_target(event: dict) -> tuple[int, int] | None:
    trace = event["trace"]
    if trace["press"] == "not_applied":
        return None
    return xy(trace["last_applied_point"] or event["path"]["start"])


def swipe_samples(session: Session) -> tuple[list[Sample], int, int]:
    samples, moved, target, action = [], 0, None, 0
    for event in session.events:
        if event["type"] == "swipe":
            target = swipe_target(event)
            action += target is not None
        elif event["type"] in ("frame", "evidence") and target and "capture" in event:
            if session.pointer_stayed(event, target):
                samples.append(Sample(session.capture(event), target, action))
            else:
                moved += 1
    return first_captures(samples), moved, action


def largest_shape(mask: np.ndarray, reach: int) -> np.ndarray:
    """Keep the largest group of pixels that are within reach of each other."""
    remaining = {(int(y), int(x)) for y, x in np.argwhere(mask)}
    best: list[tuple[int, int]] = []
    steps = [(dy, dx) for dy in range(-reach, reach + 1) for dx in range(-reach, reach + 1)]
    while remaining:
        group = [remaining.pop()]
        for y, x in group:
            for dy, dx in steps:
                neighbor = (y + dy, x + dx)
                if neighbor in remaining:
                    remaining.remove(neighbor)
                    group.append(neighbor)
        if len(group) > len(best):
            best = group
    kept = np.zeros_like(mask)
    if best:
        kept[tuple(np.array(best).T)] = True
    return kept


def cut_template(image: np.ndarray, without: np.ndarray, target: tuple[int, int], scale: float) -> Template | None:
    """The bright pixels that differ near the target. The highest one is the fingertip."""
    before, after = round(TEMPLATE_BEFORE * scale), round(TEMPLATE_AFTER * scale)
    left, top = max(0, target[0] - before), max(0, target[1] - before)
    area = np.s_[top:target[1] + after, left:target[0] + after]
    window = image[area]
    opaque = (np.abs(window - without[area]).max(2) > 40) & (window.min(2) > 150)
    opaque = largest_shape(opaque, max(1, round(2 * scale)))
    ys, xs = np.nonzero(opaque)
    if len(ys) < SAMPLED_PIXELS * scale * scale:
        return None
    tip = ys.argmin()
    keep = np.unique(np.linspace(0, len(ys) - 1, SAMPLED_PIXELS).round().astype(int))
    offsets = np.column_stack([xs[keep] - xs[tip], ys[keep] - ys[tip]])
    return Template(offsets, window[ys[keep], xs[keep]])


def find_cursor(image: np.ndarray, template: Template, scale: float) -> Match:
    """Rank every position with a few pixels, then compare all sampled pixels at the best ones."""
    left, top, right, bottom = (round(value * scale) for value in SEARCH)
    reach_x, reach_y = template.offsets.max(0)
    right = min(right, image.shape[1] - int(reach_x))
    bottom = min(bottom, image.shape[0] - int(reach_y))
    # The cursor is white and the covenant rings have no red.
    red = image[:, :, 0].copy()
    coarse = np.zeros((bottom - top, right - left), np.int32)
    step = len(template.offsets) // COARSE_PIXELS
    for (dx, dy), color in zip(template.offsets[::step], template.colors[::step]):
        coarse += np.abs(red[top + dy:bottom + dy, left + dx:right + dx] - color[0])

    def best_of(costs: np.ndarray) -> tuple[float, int, int]:
        ys, xs = np.unravel_index(np.argpartition(costs, CANDIDATES, axis=None)[:CANDIDATES], costs.shape)
        pixels = image[top + ys[:, None] + template.offsets[:, 1], left + xs[:, None] + template.offsets[:, 0]]
        errors = np.abs(pixels - template.colors).mean((1, 2))
        i = errors.argmin()
        return float(errors[i]), int(xs[i]), int(ys[i])

    error, x, y = best_of(coarse)
    near = round(6 * scale)
    coarse[max(0, y - near):y + near + 1, max(0, x - near):x + near + 1] = np.iinfo(np.int32).max
    return Match((left + x, top + y), error, best_of(coarse)[0])


def choose_template(session: Session, samples: list[Sample]) -> Template:
    """Cut a template at every point and keep the one that the other points confirm best."""
    first = {}
    for sample in samples:
        first.setdefault(sample.point, sample)
    if len(first) < 2:
        raise Unusable("the cursor has to rest on at least two hover points while the mouse is not touched")
    images = {point: session.image(sample.capture) for point, sample in first.items()}
    best, best_error = None, math.inf
    for point, other in itertools.permutations(first, 2):
        if abs(first[point].target[0] - first[other].target[0]) < (TEMPLATE_BEFORE + TEMPLATE_AFTER) * session.scale:
            continue
        template = cut_template(images[point], images[other], first[point].target, session.scale)
        if template is None:
            continue
        matches = [find_cursor(images[p], template, session.scale) for p in first if p != point]
        worst = max(match.error if match.found else math.inf for match in matches)
        if worst < best_error:
            best, best_error = template, worst
    if best is None:
        raise Unusable("no cursor shape is visible at every hover point in the captures")
    return best


def bar_shift(session: Session) -> float | None:
    """The largest movement of the covenant bar between recognized frames. None when it was never read."""
    positions = []
    for event in session.events:
        if event["type"] != "frame":
            continue
        path = session.directory / "states" / f"{event['record_id']}.json"
        try:
            state = json.loads(path.read_text(encoding="utf-8"))
        except (OSError, ValueError) as error:
            raise Unusable(f"cannot read the covenant bar in {path}: {error}") from error
        if not matches(state, {"covenant_bar": {"lattice_x": (int, float, type(None))}}):
            raise Unusable(f"invalid covenant_bar.lattice_x in {path}")
        lattice_x = state["covenant_bar"]["lattice_x"]
        if lattice_x is not None:
            positions.append(lattice_x)
    return max(positions) - min(positions) if positions else None


def measure(session: Session, samples: list[Sample], template: Template) -> list[dict]:
    rows = []
    for sample in samples:
        match = find_cursor(session.image(sample.capture), template, session.scale)
        row = {"capture": sample.capture.parent.name, "action": sample.action,
               "commanded": [round(v / session.scale, 2) for v in sample.target],
               "match_error": round(match.error, 2), "runner_up": round(match.runner_up, 2),
               "tip": None, "offset": None}
        if match.found:
            row["tip"] = [round(v / session.scale, 2) for v in match.tip]
            row["offset"] = [(a - b) / session.scale for a, b in zip(match.tip, sample.target)]
        rows.append(row)
    return rows


def rounded(rows: list[dict]) -> list[dict]:
    return [{**row, "offset": row["offset"] and [round(v, 2) for v in row["offset"]]} for row in rows]


def check_hover(session: Session) -> tuple[dict, Template | None, list[float] | None]:
    if session.mode != "hover":
        raise Unusable(f"{session.directory} is not a hover session")
    samples, moved = hover_samples(session)
    failures = []
    for point in range(1, 5):
        hovers = len({sample.action for sample in samples if sample.point == point})
        if hovers < HOVERS_PER_POINT:
            failures.append(f"point {point} has {hovers} usable hovers, {HOVERS_PER_POINT} are required")
    template = choose_template(session, samples)
    rows = measure(session, samples, template)
    for row, sample in zip(rows, samples):
        row["point"] = sample.point
    result = {"samples": rounded(rows), "pointer_moved_by_user": moved, "offset": None,
              "largest_displacement_error": None, "bar_shift": bar_shift(session)}
    missing = sum(row["offset"] is None for row in rows)
    if missing:
        failures.append(f"the cursor was not found in {missing} captures")
        return {"passed": False, "failures": failures, **result}, None, None

    offsets = [row["offset"] for row in rows]
    # The displacement error of two samples equals the distance between their offsets.
    largest = max((math.dist(a, b) for a, b in itertools.combinations(offsets, 2)), default=0.0)
    offset = [float(value) for value in np.median(offsets, axis=0)]
    result["largest_displacement_error"] = round(largest, 2)
    result["offset"] = [round(value, 2) for value in offset]
    if exceeds(largest, MAX_DISPLACEMENT_ERROR):
        failures.append(f"a measured displacement differs from the command by {largest:.2f}, "
                        f"the limit is {MAX_DISPLACEMENT_ERROR}")
    if exceeds(math.hypot(*offset), MAX_OFFSET):
        failures.append(f"the fingertip is {math.hypot(*offset):.2f} from the commanded point, the limit is {MAX_OFFSET}")
    if result["bar_shift"] is None:
        failures.append("the covenant bar was never read")
    elif exceeds(result["bar_shift"], MAX_BAR_SHIFT):
        failures.append(f"the covenant bar moved by {result['bar_shift']:.2f}, the limit is {MAX_BAR_SHIFT}")
    return {"passed": not failures, "failures": failures, **result}, template, offset


def check_swipe(session: Session, hover: Session) -> dict:
    if session.mode != "swipe":
        raise Unusable(f"{session.directory} is not a swipe session")
    if (session.width, session.height) != (hover.width, hover.height):
        raise Unusable("the swipe and hover sessions have different client sizes")
    hover_result, template, offset = check_hover(hover)
    if not hover_result["passed"]:
        raise Unusable("the hover session did not pass: " + "; ".join(hover_result["failures"]))
    samples, moved, swipes = swipe_samples(session)
    if not swipes:
        raise Unusable("the session has no swipe that pressed the button")
    rows = measure(session, samples, template)
    failures = []
    for row in rows:
        error = None if row["offset"] is None else math.dist(row["offset"], offset)
        row["error"] = None if error is None else round(error, 2)
        if error is None:
            failures.append(f"swipe {row['action']}: the cursor was not found in {row['capture']}")
        elif exceeds(error, MAX_DISPLACEMENT_ERROR):
            failures.append(f"swipe {row['action']}: the cursor is {round(error, 4)} from the expected point "
                            f"in {row['capture']}, the limit is {MAX_DISPLACEMENT_ERROR}")
    checked = {row["action"] for row in rows}
    failures += [f"swipe {n}: no usable capture" for n in range(1, swipes + 1) if n not in checked]
    return {"passed": not failures, "failures": failures, "samples": rounded(rows),
            "pointer_moved_by_user": moved, "hover_offset": hover_result["offset"]}


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("hover").add_argument("session", type=Path)
    swipe = commands.add_parser("swipe")
    swipe.add_argument("session", type=Path)
    swipe.add_argument("--hover", type=Path, required=True)
    options = parser.parse_args(argv)
    try:
        session = Session(options.session)
        result = check_hover(session)[0] if options.command == "hover" else check_swipe(session, Session(options.hover))
    except Unusable as error:
        print(json.dumps({"passed": False, "error": str(error)}, ensure_ascii=False))
        return 2
    print(json.dumps(result, ensure_ascii=False, indent=2))
    return 0 if result["passed"] else 1


if __name__ == "__main__":
    sys.exit(main())
