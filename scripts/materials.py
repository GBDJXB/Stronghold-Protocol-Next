"""Archive large local material on a removable drive and track it in Git by checksum.

An item is a file or folder under <main checkout>/captures. Git tracks only
materials/<item>.tsv: SHA-256, size and path of every file, never the content.
An archived folder is replaced by a junction to the drive, so existing paths keep
working while the drive is connected.

    python -X utf8 scripts/materials.py init G:               mark a drive as the material drive
    python -X utf8 scripts/materials.py index ITEM...         write manifests from the current files
    python -X utf8 scripts/materials.py archive ITEM...       copy, verify, then replace the original
    python -X utf8 scripts/materials.py link                  repair junctions after a drive letter change
    python -X utf8 scripts/materials.py status [--verify]     check every item; --verify reads every byte

Exit codes: 0 all good, 1 damaged, missing or not archived as expected, 2 refused or drive not connected.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import shutil
import string
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
FOLDER = "Stronghold-Protocol-Next"
MARKER = "stronghold-materials.json"
SCHEMA = "stronghold-materials/1"
Manifest = dict[str, tuple[str, int]]  # relative path -> (sha256, size)


class Refused(Exception):
    """A precondition failed; the message says what to do instead."""


def find_drive() -> Path | None:
    hits = []
    for letter in string.ascii_uppercase:
        root = Path(f"{letter}:/{FOLDER}")
        try:
            if json.loads((root / MARKER).read_text(encoding="utf-8")).get("schema") == SCHEMA:
                hits.append(root)
        except (OSError, ValueError):
            continue
    if len(hits) > 1:
        raise Refused(f"more than one material drive is connected: {[str(h) for h in hits]}")
    return hits[0] if hits else None


def main_captures() -> Path:
    out = subprocess.run(["git", "rev-parse", "--path-format=absolute", "--git-common-dir"],
                         cwd=REPO, capture_output=True, text=True, check=True).stdout.strip()
    return Path(out).parent / "captures"


def digest(path: Path) -> tuple[str, int]:
    h, size = hashlib.sha256(), 0
    with path.open("rb") as f:
        while block := f.read(1 << 22):
            h.update(block)
            size += len(block)
    return h.hexdigest(), size


def files_of(item: Path) -> dict[str, Path]:
    """Relative path -> file. A single file is listed under its own name."""
    if item.is_file():
        return {item.name: item}
    found = {}
    for folder, dirs, names in os.walk(item):
        for d in dirs:
            if (Path(folder) / d).is_junction() or (Path(folder) / d).is_symlink():
                raise Refused(f"{Path(folder) / d} is a link; archive its target separately")
        for name in names:
            path = Path(folder) / name
            found[path.relative_to(item).as_posix()] = path
    return found


def scan(item: Path, jobs: int) -> Manifest:
    files = files_of(item)
    with ThreadPoolExecutor(jobs) as ex:
        return dict(zip(files, ex.map(digest, files.values())))


def differences(expected: Manifest, item: Path, verify: bool, jobs: int) -> list[str]:
    if not item.exists():
        return ["missing"]
    files = files_of(item)
    out = [f"missing file {n}" for n in expected if n not in files]
    out += [f"extra file {n}" for n in files if n not in expected]
    shared = [n for n in expected if n in files]
    if verify:
        with ThreadPoolExecutor(jobs) as ex:
            actual = zip(shared, ex.map(lambda n: digest(files[n]), shared))
            out += [f"changed file {n}" for n, got in actual if got != expected[n]]
    else:
        out += [f"wrong size {n}" for n in shared if files[n].stat().st_size != expected[n][1]]
    return out


class Store:
    def __init__(self, captures: Path, manifests: Path, drive: Path | None, jobs: int = 4):
        self.captures, self.manifests, self.drive, self.jobs = captures, manifests, drive, jobs

    def manifest_path(self, item: str) -> Path:
        parts = item.split("/")
        if not item or any(p in ("", ".", "..") or "\\" in p or ":" in p for p in parts):
            raise Refused(f"not a path below captures: {item!r}")
        return self.manifests / f"{item}.tsv"

    def items(self) -> list[str]:
        return sorted(p.relative_to(self.manifests).as_posix()[:-4] for p in self.manifests.rglob("*.tsv"))

    def read(self, item: str) -> Manifest:
        path = self.manifest_path(item)
        if not path.is_file():
            raise Refused(f"{item} has no manifest; run index first")
        rows = (line.split("\t") for line in path.read_text(encoding="utf-8").splitlines())
        return {name: (sha, int(size)) for sha, size, name in rows}

    def need_drive(self) -> Path:
        if self.drive is None:
            raise Refused("the material drive is not connected")
        return self.drive

    def index(self, item: str) -> int:
        path = self.manifest_path(item)
        source = self.captures / item
        if not source.exists() and self.drive:
            source = self.drive / item
        if not source.exists():
            raise Refused(f"{item} is neither in captures nor on a connected material drive")
        manifest = scan(source, self.jobs)
        if not manifest:
            raise Refused(f"{item} contains no files")
        if path.is_file() and self.read(item) != manifest:
            raise Refused(f"{item} differs from its manifest; delete the manifest only if the change is intended")
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text("".join(f"{sha}\t{size}\t{name}\n" for name, (sha, size) in sorted(manifest.items())),
                        encoding="utf-8", newline="\n")
        return sum(size for _, size in manifest.values())

    def archive(self, item: str) -> None:
        """The original is deleted only after the copy on the drive matches the manifest byte for byte."""
        expected, local, target = self.read(item), self.captures / item, self.need_drive() / item
        if local.is_junction() or (not local.exists() and target.is_file()):
            if bad := differences(expected, target, True, self.jobs):
                raise Refused(f"{item} is already archived but damaged: {bad[:5]}")
            return
        if bad := differences(expected, local, True, self.jobs):
            raise Refused(f"{item} does not match its manifest: {bad[:5]}")
        if target.exists() and any(d.startswith("extra") for d in differences(expected, target, False, self.jobs)):
            raise Refused(f"{target} holds files that are not in the manifest")
        target.parent.mkdir(parents=True, exist_ok=True)
        # /J skips the system cache, so the check below reads what the drive really stored.
        where = [local, target, "/E"] if local.is_dir() else [local.parent, target.parent, local.name]
        r = subprocess.run(["robocopy", *map(str, where), "/J", "/COPY:DAT", "/DCOPY:DAT", "/R:1", "/W:2",
                            "/NFL", "/NDL", "/NJH", "/NJS", "/NP"], capture_output=True)
        if r.returncode >= 8:
            raise Refused(f"copying {item} failed (robocopy {r.returncode}); the original is untouched")
        if bad := differences(expected, target, True, self.jobs):
            raise Refused(f"the copy of {item} is damaged, the original is untouched: {bad[:5]}")
        if local.is_file():
            local.unlink()
            return
        aside = local.with_name(local.name + ".archived")
        local.rename(aside)
        try:
            junction(local, target)
        except BaseException:
            aside.rename(local)
            raise
        shutil.rmtree(aside)

    def link(self) -> list[str]:
        drive, changed = self.need_drive(), []
        for item in self.items():
            local, target = self.captures / item, drive / item
            if not target.is_dir() or (local.exists() and not local.is_junction()):
                continue
            if local.is_junction():
                if local.exists() and local.samefile(target):
                    continue
                local.rmdir()  # removes the link, never its target
            junction(local, target)
            changed.append(item)
        return changed

    def status(self, verify: bool) -> list[tuple[str, str, list[str]]]:
        """(item, state, problems) with state local, drive, offline or missing."""
        rows = []
        for item in self.items():
            local = self.captures / item
            on_drive = self.drive / item if self.drive else None
            if local.exists() and not local.is_junction():
                state, where = "local", local
            elif on_drive and on_drive.exists():
                state, where = "drive", on_drive
            else:
                rows.append((item, "missing" if self.drive else "offline", []))
                continue
            problems = differences(self.read(item), where, verify, self.jobs)
            if state == "drive" and where.is_dir() and not (local.exists() and local.samefile(where)):
                problems.append("junction is broken; run link")
            rows.append((item, state, problems))
        return rows


def junction(link: Path, target: Path) -> None:
    link.parent.mkdir(parents=True, exist_ok=True)
    import _winapi
    _winapi.CreateJunction(str(target.resolve()), str(link))


def main(argv: list[str] | None = None) -> int:
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--jobs", type=int, default=4)
    sub = p.add_subparsers(dest="command", required=True)
    sub.add_parser("init").add_argument("drive")
    for name in ("index", "archive"):
        sub.add_parser(name).add_argument("items", nargs="+", metavar="ITEM")
    sub.add_parser("link")
    sub.add_parser("status").add_argument("--verify", action="store_true")
    args = p.parse_args(argv)
    try:
        if args.command == "init":
            if len(args.drive) != 2 or args.drive[0] not in string.ascii_letters or args.drive[1] != ":":
                raise Refused("pass a drive such as G:")
            if not Path(args.drive + "/").exists():
                raise Refused(f"{args.drive} is not connected")
            root = Path(f"{args.drive}/{FOLDER}")
            root.mkdir(exist_ok=True)
            (root / MARKER).write_text(json.dumps({"schema": SCHEMA}) + "\n", encoding="utf-8")
            print(f"{root} is the material drive")
            return 0
        store = Store(main_captures(), REPO / "materials", find_drive(), args.jobs)
        if args.command == "index":
            for item in args.items:
                print(f"{item}: {store.index(item) / 1e9:.2f} GB indexed", flush=True)
        elif args.command == "archive":
            for item in args.items:
                store.archive(item)
                print(f"{item}: archived", flush=True)
        elif args.command == "link":
            print("\n".join(store.link()) or "all junctions are correct")
        else:
            rows = store.status(args.verify)
            for item, state, problems in rows:
                print(f"{state:8}{item}{': ' if problems else ''}{'; '.join(problems[:5])}")
            if any(problems or state == "missing" for _, state, problems in rows):
                return 1
            if any(state == "offline" for _, state, _ in rows):
                raise Refused("the material drive is not connected, so offline items were not checked")
        return 0
    except Refused as e:
        print(f"refused: {e}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
