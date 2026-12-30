# REC 内核的可选开发修复

本目录保留 72 份通用修复与第 08 号 FKI 专用修复。默认构建只读取实测的 `source/`，保留其中四处内存改动。这里的组合只验证了源码重放，尚未做组合编译或实机验收。

[清单](series.json)沿用 Android 分支的顺序、摘要和两棵开发树。清单中的 `fki` 树从 pre.2 出发，未包含 REC 内存改动。各项修复的用途与限制见 [Android 修复说明](https://github.com/OneFeiFan/gki-kernel-5.10-xiaomi-pad6max/blob/5db9ef9b0e9bfd1eea8884a93f790285efebc8e4/patches/fixes/README.md)。

从仓库根目录执行以下命令，在临时索引验证含 REC 内存改动的开发树。需要使用与本提交相符的补丁目录。操作不改动工作区或原索引。

~~~bash
(
  set -eu
  export LC_ALL=C
  tmp=$(mktemp -d)
  export GIT_INDEX_FILE="$tmp/index"
  trap 'rm -f -- "$tmp/index" "$tmp/index.lock"; rmdir -- "$tmp"' EXIT
  git read-tree HEAD:source
  git apply --cached --whitespace=error patches/fixes/*.diff
  tree=$(git write-tree)
  test "$tree" = 6e48789e236e1647f2db02f9dd417cbbecbf70ad
  printf 'REC development tree %s\n' "$tree"
)
~~~

交叉核对时，以合并保留的 `b8c055f96406dcc19a5db379ada6056838791cb8:source` 为起点，加入 `82bdfaa28:source` 到 `fc0dfd53e:source` 之间的四处内存改动，结果一致。请勿对实测源码重复应用内存补丁。
