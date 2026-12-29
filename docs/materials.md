# 素材归档

大体积截图和数据包放在移动硬盘的 `Stronghold-Protocol-Next/` 下。Git 只追踪 `materials/` 中的清单，每行是一个文件的 SHA-256、大小和路径。截图含玩家信息，不进仓库；来源和用途说明留在本地。

```
python -X utf8 scripts/materials.py init G:              # 首次使用时标记硬盘
python -X utf8 scripts/materials.py index <素材>         # 生成清单，路径相对主工作区的 captures/
python -X utf8 scripts/materials.py archive <素材>       # 搬到硬盘
python -X utf8 scripts/materials.py status               # 检查文件是否齐全、大小是否正确
python -X utf8 scripts/materials.py status --verify      # 逐字节核对，较慢
python -X utf8 scripts/materials.py link                 # 盘符变化后修复链接
```

- `archive` 先核对原件与清单，再复制并重新读取硬盘上的副本。全部一致后才删除原件，任何一步不符都保留原件。
- 文件夹搬走后，原位置留下指向硬盘的目录链接，旧路径在硬盘接上时照常可用。单个文件（如压缩包）不留链接。
- 脚本按标记文件 `stronghold-materials.json` 找硬盘，不依赖盘符。
- 硬盘未连接时，`status` 把已归档素材列为 `offline` 并以退出码 2 结束。`package_dev.py` 会拒绝运行，不会跳过这些素材。
- 拔盘不影响 Git、编译和不读取真实截图的检查。
- 清单只能发现丢失或损坏，不能恢复文件。归档后硬盘上是唯一一份，重要的原始压缩包应另存一份。
- 验收包可以直接对压缩包生成清单，不解压、不查看。
