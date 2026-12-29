"""Development loop for arkocr recorder packages: analyze, contact sheets, score, regress.

Every command that reads package frames first checks the package against the
development/acceptance registry (split.json). Acceptance packages are scored once,
on frozen code, so a development run on one is refused.

    python -X utf8 scripts/package_dev.py analyze <package> --out DIR --maa-root DIR --purpose development
    python -X utf8 scripts/package_dev.py sheets  <package> --out DIR --purpose development
    python -X utf8 scripts/package_dev.py score   --labels labels.tsv --run DIR
    python -X utf8 scripts/package_dev.py regress --exe-a OLD --exe-b NEW --out DIR --maa-root DIR [--wgc-dataset DIR ...]

Private data stays outside the repository. By default the registry is
<main checkout>/.scratch/default-skin-fields/split.json and packages are read from
<main checkout>/captures/arkocr-packages/extracted, so worktrees share them.
"""
from __future__ import annotations

import argparse
import collections
import dataclasses
import datetime
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
FIELDS = ("round", "funds", "stage", "remaining_time")
RUN_SCHEMA = 1


class Refused(Exception):
    """A precondition failed; the message says what to do instead."""


# ---------------------------------------------------------------- registry

@dataclasses.dataclass(frozen=True)
class Split:
    development: frozenset[str]
    acceptance: frozenset[str]

    @staticmethod
    def load(path: Path) -> "Split":
        if not path.is_file():
            raise Refused(f"registry not found: {path}. Pass --split.")
        doc = json.loads(path.read_text(encoding="utf-8"))
        dev = set(doc.get("development", [])) | set(doc.get("former_acceptance", []))
        acc = set(doc.get("acceptance", []))
        for key in dev | acc:
            if not re.fullmatch(r"[0-9a-f]{12}", key):
                raise Refused(f"registry entry is not a 12-hex package key: {key!r}")
        if dev & acc:
            raise Refused(f"registry lists packages as both development and acceptance: {sorted(dev & acc)}")
        return Split(frozenset(dev), frozenset(acc))

    def check(self, key: str, purpose: str) -> None:
        if key in self.acceptance:
            if purpose != "acceptance":
                raise Refused(f"{key} is an acceptance package. Development runs on it are refused; "
                              "it is scored once with --purpose acceptance on frozen code.")
        elif key in self.development:
            if purpose != "development":
                raise Refused(f"{key} is registered for development, not acceptance.")
        else:
            raise Refused(f"{key} is not registered in split.json. Ask the user whether it is for "
                          "development or acceptance and register it first.")


def main_checkout() -> Path:
    out = subprocess.run(["git", "rev-parse", "--path-format=absolute", "--git-common-dir"],
                         cwd=REPO, capture_output=True, text=True, check=True).stdout.strip()
    return Path(out).parent


def package_key(package: str) -> str:
    m = re.fullmatch(r"(?:arkocr-\d{8}T\d{6}Z-)?([0-9a-f]{12})", package)
    if not m:
        raise Refused(f"not an arkocr package id or 12-hex key: {package!r}")
    return m.group(1)


def require_connected(pkg: Path) -> None:
    """An archived package is a junction to the material drive (scripts/materials.py)."""
    if pkg.is_junction() and not pkg.exists():
        raise Refused(f"{pkg.name} is on the material drive, which is not connected. Connect it, "
                      "then run scripts/materials.py link if its drive letter changed.")


def package_dir(root: Path, key: str) -> Path:
    hits = sorted(root.glob(f"arkocr-*-{key}"))
    if len(hits) != 1:
        raise Refused(f"expected one extracted package for {key} under {root}, found {len(hits)}. "
                      "Extract the zip from captures/arkocr-packages/zips first.")
    require_connected(hits[0])
    return hits[0]


def frame_numbers(pkg: Path) -> list[int]:
    manifest = json.loads((pkg / "manifest.json").read_text(encoding="utf-8"))
    n = manifest["frame_count"]
    missing = [i for i in range(1, n + 1) if not (pkg / "frames" / f"{i:06d}.jpg").is_file()]
    if missing:
        raise Refused(f"{pkg.name}: manifest lists {n} frames but {len(missing)} JPEGs are missing, e.g. {missing[:5]}")
    return list(range(1, n + 1))


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for block in iter(lambda: f.read(1 << 22), b""):
            h.update(block)
    return h.hexdigest()


def git_state() -> dict:
    def git(*a):
        return subprocess.run(["git", *a], cwd=REPO, capture_output=True, text=True, check=True).stdout.strip()
    return {"head": git("rev-parse", "HEAD"), "dirty": bool(git("status", "--porcelain"))}


def opened_package(args) -> tuple[str, Path]:
    """Registry check first, then locate the package; nothing reads frames before this passes."""
    key = package_key(args.package)
    Split.load(args.split).check(key, args.purpose)
    return key, package_dir(args.packages, key)


# ---------------------------------------------------------------- analyze

def analysis_row(n: int, rc: int, d: dict) -> dict:
    cat = d.get("category")
    short = {"ordinary_in_game": "ORD", "out_of_game": "OUT", "unknown": "unk"}.get(
        cat, f"SP:{d.get('special_view')}" if cat == "special_in_game" else str(cat))
    row = {"frame": n, "exit": rc, "screen": short, "reason": d.get("reason")}
    for f in FIELDS:
        v = d.get(f) or {}
        row[f] = "" if v.get("value") is None else v["value"]
    for f in FIELDS:
        v = d.get(f) or {}
        row[f + "_reason"] = v.get("reason")
        row[f + "_raw"] = v.get("raw_text")
        row[f + "_conf"] = "" if v.get("confidence") is None else round(v["confidence"], 4)
    row["covenant_alignment"] = (d.get("covenant_bar") or {}).get("alignment")
    row["covenant_layers"] = json.dumps(d.get("covenant_layers"), ensure_ascii=False) if d.get("covenant_layers") else ""
    return row


def write_tsv(path: Path, rows: list[dict]) -> None:
    cols = list(rows[0])
    lines = ["\t".join(cols)] + ["\t".join("" if r[c] is None else str(r[c]).replace("\t", " ") for c in cols) for r in rows]
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def cmd_analyze(args) -> int:
    key, pkg = opened_package(args)
    exe = args.exe.resolve()
    if not exe.is_file():
        raise Refused(f"executable not found: {exe}. Build with scripts/build.ps1 or pass --exe.")
    git = git_state()
    if args.purpose == "acceptance":
        if git["dirty"]:
            raise Refused("acceptance runs need frozen code: commit the working tree first.")
        if not exe.is_relative_to(REPO / "build"):
            raise Refused("acceptance runs must use the executable built from this checkout (build/), "
                          "so the recorded commit is the code that was scored.")
    frames = frame_numbers(pkg)
    out = args.out.resolve()
    run = {"schema": RUN_SCHEMA, "package_id": pkg.name, "purpose": args.purpose,
           "exe": {"path": str(exe), "sha256": sha256(exe)}, "maa_root": str(args.maa_root.resolve()),
           "checkout": git, "frames": len(frames)}
    run_path = out / "run.json"
    if run_path.exists():
        old = json.loads(run_path.read_text(encoding="utf-8"))
        same = {k: old.get(k) for k in ("schema", "package_id", "purpose", "maa_root")} | {"exe": old.get("exe", {}).get("sha256")}
        want = {k: run[k] for k in ("schema", "package_id", "purpose", "maa_root")} | {"exe": run["exe"]["sha256"]}
        if same != want:
            raise Refused(f"{out} holds a run with different inputs {same}; use a new --out.")
    elif out.exists() and any(out.iterdir()):
        raise Refused(f"{out} is not empty and has no run.json; use a new --out.")
    analysis, states, pending = out / "analysis", out / "states", out / "pending"
    for d in (analysis, states, pending):
        d.mkdir(parents=True, exist_ok=True)
    run["started_utc"] = datetime.datetime.now(datetime.timezone.utc).isoformat()
    run_path.write_text(json.dumps(run, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")

    def one(n: int) -> None:
        done = analysis / f"{n:06d}.json"
        if done.exists():
            return
        work = pending / f"{n:06d}"
        shutil.rmtree(work, ignore_errors=True)
        work.mkdir()
        r = subprocess.run([str(exe), "analyze-archive", "--archive", str(pkg), "--frame", str(n),
                            "--maa-root", run["maa_root"], "--state-output", str(work)], capture_output=True)
        (analysis / f"{n:06d}.rc").write_text(f"{r.returncode}\n", encoding="ascii")
        if r.stderr:
            (analysis / f"{n:06d}.err").write_bytes(r.stderr)
        for record in work.iterdir():
            os.replace(record, states / record.name)
        work.rmdir()
        tmp = done.with_suffix(".tmp")
        tmp.write_bytes(r.stdout)
        os.replace(tmp, done)  # the .json appearing last marks the frame complete

    todo = [n for n in frames if not (analysis / f"{n:06d}.json").exists()]
    print(f"{pkg.name}: {len(frames)} frames, {len(frames) - len(todo)} already done, running {len(todo)} with {args.jobs} jobs",
          flush=True)
    with ThreadPoolExecutor(args.jobs) as ex:
        for i, _ in enumerate(ex.map(one, todo), 1):
            if i % 100 == 0:
                print(f"  {i}/{len(todo)}", flush=True)
    pending.rmdir()

    rows, codes = [], collections.Counter()
    for n in frames:
        rc = int((analysis / f"{n:06d}.rc").read_text(encoding="ascii"))
        codes[rc] += 1
        text = (analysis / f"{n:06d}.json").read_text(encoding="utf-8")
        rows.append(analysis_row(n, rc, json.loads(text) if text.strip() else {}))
    write_tsv(out / "frames.tsv", rows)
    replay = subprocess.run([str(exe), "replay-states", "--records", str(states)], capture_output=True)
    (out / "replay.jsonl").write_bytes(replay.stdout)
    if replay.stderr:
        (out / "replay.err").write_bytes(replay.stderr)
    run.update(finished_utc=datetime.datetime.now(datetime.timezone.utc).isoformat(),
               exit_codes={str(k): v for k, v in sorted(codes.items())}, replay_exit=replay.returncode)
    run_path.write_text(json.dumps(run, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    screens = collections.Counter(r["screen"] for r in rows)
    print(f"exit codes {dict(codes)}; replay exit {replay.returncode}; screens {dict(screens.most_common())}")
    print(f"wrote {out / 'frames.tsv'}, {out / 'replay.jsonl'}")
    if args.sheets:
        make_sheets(pkg, out / "sheets")
    return 0 if set(codes) == {0} and replay.returncode == 0 else 1


# ---------------------------------------------------------------- sheets

def make_sheets(pkg: Path, out: Path, per_side: int = 3, cell: tuple[int, int] = (640, 360)) -> None:
    from PIL import Image, ImageDraw, ImageFont
    out.mkdir(parents=True, exist_ok=True)
    frames = frame_numbers(pkg)
    try:
        font = ImageFont.truetype("arial.ttf", 28)
    except OSError:
        font = ImageFont.load_default()
    step = per_side * per_side
    for start in range(0, len(frames), step):
        sheet = Image.new("RGB", (cell[0] * per_side, cell[1] * per_side), "black")
        draw = ImageDraw.Draw(sheet)
        for k, n in enumerate(frames[start:start + step]):
            with Image.open(pkg / "frames" / f"{n:06d}.jpg") as im:
                im.draft("RGB", cell)
                im = im.convert("RGB")
                im.thumbnail(cell)
            x, y = (k % per_side) * cell[0], (k // per_side) * cell[1]
            sheet.paste(im, (x, y))
            draw.rectangle((x, y, x + 90, y + 34), fill="red")
            draw.text((x + 6, y + 2), str(n), fill="white", font=font)
        sheet.save(out / f"{package_key(pkg.name)}_{frames[start]:04d}.jpg", quality=85)
    print(f"wrote {-(-len(frames) // step)} sheets of {len(frames)} frames to {out}")


def cmd_sheets(args) -> int:
    _, pkg = opened_package(args)
    make_sheets(pkg, args.out.resolve())
    return 0


# ---------------------------------------------------------------- score

LABEL_COLUMNS = ("package", "frames", "expected", "screen", "note", "round", "funds")
EXPECTED = re.compile(r"out_of_game|ordinary_rest|ordinary_combat|unknown|contract_gap|special:[a-z_]+")


@dataclasses.dataclass(frozen=True)
class Label:
    expected: str
    screen: str
    note: str
    round: str
    funds: str


def parse_labels(path: Path, frame_count: int) -> tuple[str, dict[int, Label]]:
    """Read range rows; every frame 1..frame_count must be labelled exactly once."""
    labels: dict[int, Label] = {}
    packages = set()
    for lineno, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        if not line.strip() or line.startswith("#"):
            continue
        cells = line.split("\t") + [""] * len(LABEL_COLUMNS)
        pkg, span, expected, screen, note, rnd, funds = (c.strip() for c in cells[:len(LABEL_COLUMNS)])
        where = f"{path}:{lineno}"
        m = re.fullmatch(r"(\d+)(?:-(\d+))?", span)
        if not m or not EXPECTED.fullmatch(expected):
            raise Refused(f"{where}: bad frames {span!r} or expected {expected!r}")
        for value, name in ((rnd, "round"), (funds, "funds")):
            if value and not value.isdigit():
                raise Refused(f"{where}: {name} must be blank or digits, got {value!r}")
        packages.add(package_key(pkg))
        a, b = int(m.group(1)), int(m.group(2) or m.group(1))
        for n in range(a, b + 1):
            if n in labels:
                raise Refused(f"{where}: frame {n} labelled twice")
            labels[n] = Label(expected, screen, note, rnd, funds)
    if len(packages) != 1:
        raise Refused(f"{path}: labels must name exactly one package, found {sorted(packages)}")
    missing = [n for n in range(1, frame_count + 1) if n not in labels]
    extra = [n for n in labels if not 1 <= n <= frame_count]
    if missing or extra:
        raise Refused(f"{path}: unlabelled frames {missing[:10]} ({len(missing)}), out-of-range {extra[:10]}")
    return packages.pop(), labels


def observed(d: dict) -> str:
    cat = d.get("category")
    if cat == "ordinary_in_game":
        return "ordinary"
    if cat == "special_in_game":
        return f"special:{d.get('special_view')}"
    return str(cat)


def score(labels: dict[int, Label], outputs: dict[int, dict]) -> dict:
    """Screen outcome per expected class, grouped mistakes, and field disagreements on accepted ordinary frames."""
    table: dict[str, collections.Counter] = collections.defaultdict(collections.Counter)
    mistakes: dict[tuple, list[int]] = collections.defaultdict(list)
    fields = []
    for n, lab in sorted(labels.items()):
        d = outputs[n]
        got = observed(d)
        want = "ordinary" if lab.expected.startswith("ordinary_") else lab.expected
        if lab.expected == "contract_gap":
            outcome = f"gap:{got}"
        elif got == want:
            outcome = "right"
        elif got == "unknown":
            outcome = "rejected"
        else:
            outcome = "WRONG"
        table[lab.expected][outcome] += 1
        if outcome in ("rejected", "WRONG"):
            mistakes[(outcome, lab.expected, lab.screen, got, d.get("reason"))].append(n)
        if got != "ordinary":
            continue
        stage = (d.get("stage") or {}).get("value")
        if lab.expected == "ordinary_rest" and stage not in (None, "rest") or \
           lab.expected == "ordinary_combat" and stage == "rest":
            fields.append((n, "stage", stage, lab.expected))
        for name in ("round", "funds"):
            value = (d.get(name) or {}).get("value")
            truth = getattr(lab, name)
            if value is None:
                continue
            if truth and str(value) != truth:
                fields.append((n, name, value, truth))
            elif not truth and name == "funds" and lab.expected == "ordinary_rest":
                fields.append((n, name, value, "unlabelled"))
    return {"table": {k: dict(v) for k, v in sorted(table.items())},
            "mistakes": sorted(([*k, v] for k, v in mistakes.items()), key=lambda x: -len(x[-1])),
            "field_disagreements": fields}


def cmd_score(args) -> int:
    run_dir = args.run.resolve()
    run = json.loads((run_dir / "run.json").read_text(encoding="utf-8"))
    pkg_key, labels = parse_labels(args.labels, run["frames"])
    if pkg_key != package_key(run["package_id"]):
        raise Refused(f"labels are for {pkg_key} but the run is {run['package_id']}")
    outputs = {}
    for n in labels:
        text = (run_dir / "analysis" / f"{n:06d}.json").read_text(encoding="utf-8")
        outputs[n] = json.loads(text) if text.strip() else {}
    result = score(labels, outputs)
    print(f"{run['package_id']} purpose={run['purpose']} exe={run['exe']['sha256'][:12]} "
          f"checkout={run['checkout']['head'][:9]}{' dirty' if run['checkout']['dirty'] else ''}")
    for expected, counts in result["table"].items():
        print(f"  {expected}: {counts}")
    print("mistakes (count, outcome, expected, labelled screen, observed, reason, frames):")
    for *k, frames in result["mistakes"]:
        print(f"  {len(frames)} {' | '.join(map(str, k))} {frames[:20]}{' ...' if len(frames) > 20 else ''}")
    print(f"field disagreements on accepted ordinary frames: {len(result['field_disagreements'])}")
    for f in result["field_disagreements"]:
        print(f"  frame {f[0]} {f[1]}: read {f[2]!r}, label {f[3]!r}")
    if args.json:
        args.json.write_text(json.dumps(result, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    return 0


# ---------------------------------------------------------------- regress

def regress_jobs(args) -> list[tuple[str, list[str]]]:
    split = Split.load(args.split)
    jobs, skipped = [], []
    for pkg in sorted(p for p in args.packages.iterdir() if p.is_dir() or p.is_junction()):
        key = package_key(pkg.name)
        if key in split.acceptance:
            skipped.append(key)
            continue
        split.check(key, "development")
        require_connected(pkg)
        for n in frame_numbers(pkg):
            jobs.append((f"{key}:{n:06d}", ["--archive", str(pkg), "--frame", str(n)]))
    if skipped:
        print(f"skipped extracted acceptance packages {skipped}; they are not used for development regressions")
    for dataset in args.wgc_dataset:
        manifest = json.loads((dataset / "manifest.json").read_text(encoding="utf-8"))
        for s in manifest["samples"]:
            jobs.append((f"{dataset.name}:{s['sample_id']}", ["--archive", s["archive_directory"]]))
    return jobs


def compare_pair(old: dict | None, new: dict | None) -> list[tuple]:
    if old is None or new is None:
        return [("FAILED RUN",)]
    diffs = []
    screen = lambda d: (d.get("category"), d.get("special_view"), d.get("reason"))
    if screen(old) != screen(new):
        diffs.append(("screen", *screen(old), "->", *screen(new)))
    for f in FIELDS:
        a, b = (old.get(f) or {}).get("value"), (new.get(f) or {}).get("value")
        if a != b:
            diffs.append((f, "gained" if a is None else "lost" if b is None else "CHANGED", a, b))
    for f in ("covenant_layers", "damage_share"):
        if (old.get(f) or None) != (new.get(f) or None):  # executables before v19 omit damage_share
            diffs.append((f,))
    return diffs


def cmd_regress(args) -> int:
    exes = [args.exe_a.resolve(), args.exe_b.resolve()]
    for exe in exes:
        if not exe.is_file():
            raise Refused(f"executable not found: {exe}")
    out = args.out.resolve()
    if out.exists() and any(out.iterdir()):
        raise Refused(f"{out} is not empty; use a new --out.")
    out.mkdir(parents=True, exist_ok=True)
    jobs = regress_jobs(args)
    maa = str(args.maa_root.resolve())
    print(f"{len(jobs)} samples x 2 executables, {args.jobs} jobs", flush=True)

    def run(job):
        name, extra = job
        res = []
        for exe in exes:
            r = subprocess.run([str(exe), "analyze-archive", *extra, "--maa-root", maa], capture_output=True)
            text = r.stdout.decode("utf-8")
            res.append(json.loads(text) if text.strip() else None)
        return name, res

    results = []
    with ThreadPoolExecutor(args.jobs) as ex:
        for i, result in enumerate(ex.map(run, jobs), 1):
            results.append(result)
            if i % 200 == 0:
                print(f"  {i}/{len(jobs)}", flush=True)
    (out / "pairs.json").write_text(json.dumps({"exe_a": str(exes[0]), "exe_b": str(exes[1]), "pairs": results},
                                               ensure_ascii=False), encoding="utf-8")
    groups: dict[tuple, list] = collections.defaultdict(list)
    for name, (old, new) in results:
        for diff in compare_pair(old, new):
            head = diff[:2] if diff[0] in FIELDS else diff
            groups[head].append(name if diff[0] not in FIELDS else (name, diff[2], diff[3]))
    lines = [f"{len(results)} samples"] + [f"{len(v)} {' '.join(map(str, k))} {v[:12]}"
                                           for k, v in sorted(groups.items(), key=lambda kv: -len(kv[1]))]
    (out / "summary.txt").write_text("\n".join(lines) + "\n", encoding="utf-8")
    print("\n".join(lines))
    return 0


# ---------------------------------------------------------------- cli

def build_parser() -> argparse.ArgumentParser:
    try:
        main = main_checkout()
    except (subprocess.CalledProcessError, FileNotFoundError):
        main = REPO
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--split", type=Path, default=main / ".scratch" / "default-skin-fields" / "split.json",
                   help="development/acceptance registry (default: main checkout)")
    p.add_argument("--packages", type=Path, default=main / "captures" / "arkocr-packages" / "extracted",
                   help="directory of extracted packages (default: main checkout)")
    sub = p.add_subparsers(dest="command", required=True)

    def package_args(s):
        s.add_argument("package", help="package id or its 12-hex key")
        s.add_argument("--purpose", required=True, choices=("development", "acceptance"))
        s.add_argument("--out", type=Path, required=True)

    a = sub.add_parser("analyze", help="analyze every frame, replay states, write frames.tsv")
    package_args(a)
    a.add_argument("--maa-root", type=Path, required=True)
    a.add_argument("--exe", type=Path, default=REPO / "build" / "x64" / "Release" / "stronghold-capture.exe")
    a.add_argument("--jobs", type=int, default=4)
    a.add_argument("--sheets", action="store_true", help="also write 3x3 contact sheets")
    a.set_defaults(func=cmd_analyze)

    s = sub.add_parser("sheets", help="3x3 contact sheets of every frame, for labelling without recognizer output")
    package_args(s)
    s.set_defaults(func=cmd_sheets)

    c = sub.add_parser("score", help="compare an analyze run with a labels file")
    c.add_argument("--labels", type=Path, required=True)
    c.add_argument("--run", type=Path, required=True)
    c.add_argument("--json", type=Path, help="also write the result as JSON")
    c.set_defaults(func=cmd_score)

    r = sub.add_parser("regress", help="two executables on every development package frame (+ WGC datasets)")
    r.add_argument("--exe-a", type=Path, required=True)
    r.add_argument("--exe-b", type=Path, required=True)
    r.add_argument("--out", type=Path, required=True)
    r.add_argument("--maa-root", type=Path, required=True)
    r.add_argument("--wgc-dataset", type=Path, action="append", default=[],
                   help="WGC dataset directory with manifest.json samples; repeatable")
    r.add_argument("--jobs", type=int, default=4)
    r.set_defaults(func=cmd_regress)
    return p


def main(argv: list[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    try:
        return args.func(args)
    except Refused as e:
        print(f"refused: {e}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
