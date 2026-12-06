# SQLite ticket 01 validation

Implementation worktree: `D:/Projects/Stronghold-Protocol-Next/.worktrees/sqlite-ticket01`.

Passed checks:

- Initial CLI tracer test RED: `sqlite-build` absent (argparse exit 2); GREEN after implementation.
- Acquisition precision slice RED: null acquisition timestamp rejected; GREEN after preserving date + acquisition note without invented seconds.
- JSON raw source description slice RED: missing public column; GREEN after retaining JSON description separately from expanded Wiki effect.
- `python -X utf8 -m unittest scripts/test_knowledge_sqlite.py`: 6 tests passed, 7.609s. Offline subprocess/public SQLite seams; synthetic rejection fixtures. Mutation matrix: UPDATE, DROP, CREATE TEMP, ATTACH, PRAGMA writes, VACUUM/INTO, writable CTE, load_extension, BEGIN, multiple statements; all published bytes unchanged. Empty/missing/interface/invalid SQL distinct; failed hashes and missing structures do not publish; old ID cannot overwrite; database works without evidence; damaged database rejected.
- `python -X utf8 -m unittest scripts/test_knowledge.py`: 26 legacy tests passed, 47.231s.
- Fixed real-source build: `python -X utf8 scripts/knowledge.py sqlite-build --manifest .scratch/sqlite-ticket01-validation/bundle.json --store .scratch/sqlite-ticket01-validation/store --snapshot-id sqlite-yan-validation`: passed.
- Fixed-source query via CLI and independent standard SQLite assertions: `yanShip`, name 炎, activation_count 3, exact Wiki effect text independently transcribed below, source condition `BOARD`, template `count_threshold_upward`, parameter string `3`, two source links, coverage flags all false: passed.

Actual result:

```text
【炎】干员攻击力+(23+0.9×层数)%
<在场6名不同的【炎】干员>战斗开始时，【炎】干员每次攻击时造成攻击力6%的随机元素损伤；全场敌人元素损伤恢复速度增加(40+0.3×层数)%
```

Fixed Wiki revision450448 SHA256 `5c5c0e6c6cd8e34a26b10ceb6dbc0ac85cbd70ed31e9501a11e6fc8a3322da97`; activity SHA256 `5a40a41e4523a3ce84cbee1b60477fff9813d954510e9c42dea192dc3b56864e`. Acquisition date2026-11-15, exact times not invented; dependency/client-build uncertainty retained. Both full raw sources preserved in local validation snapshot evidence directory. Input bundle and query output kept beside this report; neither generated database nor source material is proposed for source-control or external distribution.

Only one real covenant verified; no full-season, operator/form/member/trait/resource acceptance. No SR/OCR/game tests, Git staging/commit/push, or external writes performed. Later tickets extend content and lifecycle.

## Final integration note

本记录中的实现 worktree 已在最终验收后清理，其完整内容归档于 `build/worktree-backups/sqlite-ticket01.zip`，未提交内容未丢失。原始来源仍保留主仓库 `.scratch/static-knowledge/`；最终完整 v2 验收见 `build/sqlite-complete/validation-v2.json`，最终测试与审查见 `docs/static-knowledge-sqlite-review.md`。历史命令路径不是当前永久工作目录。
