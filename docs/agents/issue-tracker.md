# Issue tracker：GitHub

本工作树的活动规格与议题以 GitHub Issues 为准。`gh issue`、`gh pr` 等命令使用 `-R GBDJXB/Stronghold-Protocol-Next` 显式指定仓库；`gh api` 在 endpoint 中使用 `repos/GBDJXB/Stronghold-Protocol-Next/`。

## 数据边界

- GitHub 仓库是公开的。只发布已经批准公开的内容。
- 截图、数据集、标注、ZIP 和本地证据保持私有，不发布到 issue、PR 或仓库。
- `.scratch/state-recognition/` 中的原始 ticket 与 spec 仅作为只读历史参考，不再作为活动 tracker。
- 状态识别父规格：#1。原本地票 `02` → #2、`03` → #4、`05` → #3；#4 blocked by #2。

## 基本操作

- **Fetch**: `gh issue view <number> -R GBDJXB/Stronghold-Protocol-Next --json number,title,body,labels,assignees,comments`
- **List**: `gh issue list -R GBDJXB/Stronghold-Protocol-Next --state open --json number,title,labels,assignees`；按需增加 `--label` 或修改 `--state`。
- **Publish**: `gh issue create -R GBDJXB/Stronghold-Protocol-Next --title "..." --body-file <file>`。发布前确认内容符合上面的公开边界。
- **Comment / close**: 先运行 `gh issue comment <number> -R GBDJXB/Stronghold-Protocol-Next --body "..."`，再运行 `gh issue close <number> -R GBDJXB/Stronghold-Protocol-Next`。

## Native sub-issues 与 blockers

- 优先使用 GitHub native sub-issues。`gh` 2.94+ 可用 `gh issue create -R GBDJXB/Stronghold-Protocol-Next ... --parent <parent>`，或用 `gh issue edit <parent> -R GBDJXB/Stronghold-Protocol-Next --add-sub-issue <child>`；旧版可调用 GitHub API 的 `sub_issues` endpoint。
- 优先使用 native issue dependencies 表达阻塞。`gh` 2.94+ 可用 `gh issue create -R GBDJXB/Stronghold-Protocol-Next ... --blocked-by <n>,<n>` 或 `gh issue edit <child> -R GBDJXB/Stronghold-Protocol-Next --add-blocked-by <blocker>`；旧版可调用 `dependencies/blocked_by` endpoint，并使用 blocker 的 database id。
- 只有在 native 功能不可用时，才在 child body 顶部写 `Part of #<parent>` 或 `Blocked by: #<n>, #<n>` 作为回退。所有 blockers 关闭后，ticket 才解除阻塞。
- 查询 open blockers：`gh api repos/GBDJXB/Stronghold-Protocol-Next/issues/<n> --jq .issue_dependencies_summary.blocked_by`；`0` 表示可以启动。

## Pull requests

**PRs as a request surface: no.** 外部 PR 不作为功能请求进入 triage；功能请求发布为 GitHub issue。GitHub issue 与 PR 共用编号空间，裸 `#42` 无法判定类型时，先用 `gh pr view 42 -R GBDJXB/Stronghold-Protocol-Next` 解析，失败后再按 issue 读取。

## Triage

分类状态到标签的映射见 [`triage-labels.md`](triage-labels.md)。

## Wayfinding

- **Map**：单个带 `wayfinder:map` 标签的 issue，正文保存 Notes、Decisions-so-far 和 Fog。当前 map 为 #1。
- **Child ticket**：使用 native sub-issue 链接到 map，并添加 `wayfinder:research`、`wayfinder:prototype`、`wayfinder:grilling` 或 `wayfinder:task` 标签。
- **Frontier**：map 的 open children 中，未分配给任何人且没有 open blocker 的 ticket；按 map 中的顺序取第一个。
- **Claim**：`gh issue edit <n> -R GBDJXB/Stronghold-Protocol-Next --add-assignee @me`。
- **Resolve**：在 ticket 中评论答案并关闭；随后在 map 的 Decisions-so-far 中追加简短结论和链接。
