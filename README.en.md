# Stronghold-Protocol-Next
English | [简体中文](README.md)

> The linked design documents under docs/ are written in Chinese.

A standalone offline static-knowledge component supports [SQLite builds and read-only SQL queries](docs/static-knowledge-sqlite.md). The existing [JSON static-knowledge snapshot](docs/static-knowledge.md) entry point is kept. This component is separate from capture, OCR, and state records.

A research tool for "Stronghold Protocol – Regulations" in the PC version of Arknights. It currently provides one-shot, read-only Windows Graphics Capture (WGC) window captures and raw-image archiving. It also provides offline classification and field recognition within a limited scope. It sends no game input and implements neither strategies nor periodic scheduling.

## Build and offline checks

The single offline check entry point for static knowledge is `pwsh -File scripts/check-knowledge.ps1`. It runs Python syntax and whitespace checks and synthetic JSON/SQLite tests, and writes SHA256 values for the source before and after the checks to `build/knowledge-checks.json`; any source change fails acceptance for that run. `-StaticOnly` runs only static checks. Install dependencies using `python -m pip install -r scripts/knowledge-requirements.txt`. GitHub Actions uses the same entry point; local execution does not read the screen. Native capture checks still use the commands below.

The environment is Windows x64, Visual Studio 2022 MSVC v143, Windows SDK 10.0.26100.0, and PowerShell. The build uses `vswhere` from Visual Studio Installer to locate MSBuild. It does not modify PATH or other global settings.

```powershell
.\scripts\build.ps1 -Test
```

`-Test` runs offline checks for synthetic images, simulated window states, and worker-process supervision; it does not read the screen or operate the game. The script also independently parses the JSON of 10 synthetic archives. Check artifacts are stored under `build/`, and the directory is displayed when the command finishes. This check is not equivalent to on-device capture acceptance. Build output and the default capture directory `captures/` are ignored by Git.

Pre-commit checks can be enabled locally. The hook first checks whitespace errors in the staged area, then builds the current working tree and runs the same offline tests.

```powershell
git config --local core.hooksPath .githooks
```

WGC capability probe:

```powershell
.\build\x64\Release\stronghold-capture.exe --check-backend
```

This command only queries whether Windows supports WGC. It does not bind a game window, create a capture session, or collect images.

Latest local verification: the Release x64 build and 392 offline checks passed, with independent parsing of 10 synthetic archives; the game was not operated. In the current tool execution environment, `--check-backend` returns `wgc_hresult` / `0x80070005`, before a capture session is created. It has not been confirmed whether a normal desktop environment is similarly restricted, nor has it been proven that the new backend successfully captures the game; real testing must take place in a separate test conversation.

## Single capture

```powershell
.\build\x64\Release\stronghold-capture.exe capture --output .\captures
```

Available parameters:

- `--hwnd <decimal|0xhex>`: specifies a window handle; the window must still pass game-window filtering.
- `--method auto|wgc`: `auto` currently also uses WGC; `wgc` explicitly specifies the same backend.

The command does not wait for or activate the foreground window. The window must be non-minimized, visible, fully within the actual monitor area, judged opaque, and free of known obstruction. During capture, the parent process rechecks about once per second and checks the window conditions at start, after capture, and before publication; if a condition change is detected, it cancels and cleans the unpublished temporary directory. If it is busy or the 500 ms startup interval has not elapsed, it immediately returns `capture_busy` / `capture_throttled` and `retry_after_ms`; it does not queue. This throttling is shared only within the current process; separate CLI processes have no common gate, and there is no application single-instance lock.

Capture does not change the game window's focus, position, size, or opacity, and does not inject input. The system-default WGC capture border policy remains unchanged, and Windows may display a capture notification border; the mouse pointer is not included in the image.

Every completed capture is archived as `raw.png` and UTF-8 `metadata.json` in a GUID directory, including cases where the frame is over 1 second old during PNG encoding. The metadata fields `frame_age_ms_at_archive_check` / `frame_freshness` are checked after PNG encoding and before metadata is written; the `frame_age_ms_at_delivery_check` / `frame_freshness_at_delivery_check` returned by the CLI are checked again after publication. Therefore the metadata may still label the capture `fresh`, while the CLI delivery check has become `stale` because subsequent metadata writing, rechecking, and publication took time. `fresh` means the age at check time is ≤1000 ms; `stale` means it is greater than that value; `unknown` means no usable age is available. Stale or unknown frames may be used for historical archiving but cannot directly drive operations as a confirmed current state. The current production WGC path rejects frames without timestamps or stale frames; an archive may still become stale because of encoding time.

The metadata uses schema 2. `source_frame.time` is the QPC 100 ns count from WGC `SystemRelativeTime`, stored as a decimal string to avoid JSON floating-point precision loss. When the window identity cannot be fully verified, the path/creation time is left as `null` and a warning is recorded; if the identity degrades from verified to limited during rechecking, the program refuses to continue. The program does not automatically elevate privileges. Performance fields include PNG encoding time, archive check duration, PNG byte count, and working-set peaks separately recorded by the parent/worker processes; they are not GPU memory, and they cannot be added together to represent the total peak of capture-related processes.

See [capture design](docs/capture.md) for detailed behavior, limitations, metadata fields, and items still awaiting on-device verification; see [third-party sources](docs/third-party.en.md) for third-party sources and license information.

## Offline archive inspection

`build\x64\Release\stronghold-capture.exe inspect-archive --archive <archive-dir>` performs a read-only check of the schema 2 `metadata.json` and RGB8 `raw.png`, and outputs the record identifier, dimensions, and original source metadata. This inspection command does not run classification or field recognition; analysis uses analyze-archive. Offline records are always `historical`; `fresh` in metadata only represents the check made when the original archive was written and does not indicate the current frame.

The C++ call entry point is `stronghold::load_capture_archive`, see `include/stronghold/recognition.hpp`. Targeted build and synthetic archive check: `pwsh -File scripts/build.ps1 -TestRecognition` (the capture worker suite does not run). See [offline archive reader](docs/archive-reader.md) for format restrictions, error codes, and validation scope. With `--frame <n>`, `--archive` refers to the extracted arkocr recorder data package directory, and the nth JPEG frame in it is read; see [recorder data package input](docs/arkocr-input.md).

## Offline image analysis (limited support)

`build\x64\Release\stronghold-capture.exe analyze-archive --archive <archive-dir> --maa-root <absolute-path-to-trusted-MAA-installation>` uses the local MAA PaddleOCR neural model and ONNX Runtime to read compatible original images and outputs frame categories, text evidence, original sources, and model/dictionary fingerprints. Analysis reads regions according to empirically tested game layout rules (scale = min(width/1920, height/1080); controls docked left/center/right and top/center/bottom). It supports frames with aspect ratios from 4:3 to 2558×1343 and UI scale of at least 0.75 (such as 3840×2160, 2560×1440, 2048×1080, 1920×1200, 1920×1080, 1600×900, and 1440×1080). It requires the in-game "UI Scale" setting to be 100 and the default HUD skin to be used; see [recorder data package input and reference layout](docs/arkocr-input.md). It currently supports the main menu, difficulty page, normal rest phase/combat phase/post-combat wait, and the covenant detail overlay and role skill overlay (special_in_game, with special_view being covenant_overlay/role_skill_overlay). Normal in-game frames yield round, funds, phase, and remaining time. The full information page and the combat result overlay return unknown, and loading classification is not yet supported; frames with insufficient evidence return unknown. All offline results remain historical. The analysis process lowers itself to below-normal priority, so foreground programs keep getting CPU time during parallel batch runs. See [image analysis](docs/screen-analysis.md) for the specific scope, conservative mapping, error boundaries, and development TDD record.

The runtime and models come from an explicitly specified trusted local installation. The project does not redistribute these files. Local checks remain `pwsh -File scripts/build.ps1 -TestRecognition`; real development positive samples are opted in explicitly through the environment variables listed in the documentation, and real captures are not read by default. Independent sample evaluation uses `scripts/evaluate-recognition.ps1`. Development and validation serve separate purposes; returning unknown (abstaining) does not count as a successful loading classification.

`scripts/recognition-regression.ps1` checks whether the recognizer's output remains byte-for-byte unchanged, for refactors that must not change behavior. The baseline is not stored in the repository because the output contains local archive paths and recognition results from private samples. Run it in a PowerShell 7 session:

```powershell
# Record baseline. Refuse to write if the target directory exists.
& ./scripts/recognition-regression.ps1 -Record -Baseline <baseline-dir> -MaaRoot <maa-dir> `
    -DatasetDirectory <dataset-dir-1>, <dataset-dir-2>
# Rerun every archive in the baseline with the current build and compare.
& ./scripts/recognition-regression.ps1 -Compare -Baseline <baseline-dir> -MaaRoot <maa-dir> [-Report <report.json>]
```

Comparison is based on the exit code and stdout bytes. It returns 0 when everything matches; 1 when there are changes, listing each changed sample and its top-level fields; and 2 for parameter or environment errors or when a baseline output's SHA-256 differs from the recorded hash. `-DatasetDirectory` is an array parameter, and `pwsh -File` cannot pass multiple values, so it must be invoked with `&` in a pwsh session.

Use `scripts/package_dev.py` to check and improve the recognizer with recorder packages used for development. It has four subcommands: `analyze` (full recognition and state replay), `sheets` (contact sheets), `score` (comparison with per-frame labels), and `regress` (differences between two executables). Before reading a package, the script checks the local development/acceptance registry. It refuses unregistered packages, and it refuses to read an acceptance package for development. For the steps, see the project skill `.claude/skills/package-dev-run/SKILL.md`.

Overall recognition acceptance (#1) has not passed yet. In the latest frozen scoring (recognizer v10, 2026-12-07, two recorder packages not used for tuning), frames accepted as normal in-game had no misread round, funds, or remaining time. Screen classification got 3 frames wrong: two terrain description overlays were accepted as normal combat, and one fade transition was classified as out-of-game. See the [validation record](docs/arkocr-input.md#验证记录2026-12-07). The earlier v7 independent evaluation is in [that report](docs/ticket02-isolated-v7-validation-20261116.md). Classification success does not mean fields are correct, and phase, time, and funds are never filled with old values.

See [docs/state-records.md](docs/state-records.md) for historical state persistence and rereading. Add `--state-output <dir>` to `analyze-archive` to save a schema 3 state record; old schema 1 and 2 records are no longer read.

`build\x64\Release\stronghold-capture.exe replay-states --records <state-dir>` reads the state records of one capture session, sorts them by source time, and synthesizes the confirmed state frame by frame as JSON Lines. It is for offline evaluation and auditing only and is not yet wired into live capture. See [cross-frame state synthesis](docs/state-synthesis.md) for the rules.

Offline classification and normal in-game field analysis now provide limited support (normal rest phase/combat phase/post-combat wait, out-of-game menu/difficulty page, covenant detail overlay/role skill overlay); see [core field recognition](docs/core-field-recognition.md) and [historical state records](docs/state-records.md). The corresponding documents govern the supported scope and unverified items.
