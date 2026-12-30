# 为原生 macOS 准备 FKI

使用 Linux 或 WSL。将 `GKI` 指向本分支，`MAC` 指向橙狐设备树固定的 macOS 集成仓库，`ACK_ROOT` 指向原配套 ACK 5.10 工具目录。构建目录放在主仓的 `out/` 下。原始 LLVM 和构建工具不随仓库分发。

~~~sh
set -eu
umask 077
cd "$MAC"
ACK="$PWD/out/native-fki/ack"
export ACK
bash "$GKI/tools/prepare-build.sh" --check
bash "$GKI/tools/prepare-build.sh" fki "$ACK/src"
JOBS=8 bash tools/boot-menu/memory/fit/kernel.sh "$ACK"
(cd "$ACK" && sha256sum -c "$GKI/patches/rec-fit/kernel.sha256")
~~~

请使用绝对路径和新的输出目录。准备脚本拒绝额外版本参数及旧系列选择开关，检查提交中的整棵源码树、[工具链](../patches/rec-fit/toolchain.sha256)和 FIT 回执。它在 `src/common` 直接导出已合入补充分配的全部源码，写入实测时间戳 `1796832828`，最后生成 `$ACK/fit.json`。不要再运行投影脚本。

对照 [Image、符号与配置摘要](../patches/rec-fit/kernel.sha256)。出现差异时保留输出并核查工具链、模块 ABI 和输入来源。继续构建时使用主仓 `docs/REC-AI-GUIDE.md` 中的配套模块步骤。这里不打包或刷写启动镜像。
