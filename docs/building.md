# 为原生 macOS 准备 FKI

使用 Linux 或 WSL，安装 bubblewrap、Git、Python 3、GNU Make。将 `GKI` 指向本分支，`MAC` 指向配套 macOS 主仓，`ACK_ROOT` 指向原配套 ACK 5.10 的构建工具和预编译工具链目录。需要 `build/`、`prebuilts/`、`prebuilts-master/` 和 `tools/`。LLVM 采用 r416183b。上游工具链不随仓库分发。

~~~sh
set -eu
umask 077
export ACK_ROOT
ACK="$MAC/out/native-fki/ack"
JOBS=8 bash "$GKI/tools/reproduce-fki.sh" "$MAC" "$ACK"
~~~

请使用新的输出目录。[构建入口](../tools/reproduce-fki.sh)通过 [prepare-build.sh](../tools/prepare-build.sh) 直接导出 Git 中已合入内存分配改动的完整 `source/`。它固定源码时间戳 `1796832828`，核对[工具链](../patches/rec-fit/toolchain.sha256)、源码树和 FIT 回执。构建的外层隔离环境中只挂载原始构建工具、主仓内核配方和本次导出，网络关闭。内核脚本和相关头文件来自主仓的 `tools/boot-menu/memory/fit/`。

内核配置里的 `CONFIG_UNUSED_KSYMS_WHITELIST` 含绝对路径。直接在其他路径构建可以得到相同的符号表，却会改变配置、构建 ID 和 Image。构建入口把新输出临时挂载到编译器预期的位置，并不读取同名宿主目录。编译后须通过 [5 项摘要](../patches/rec-fit/kernel.sha256) 核对。失败时保存 `compile.log` 及当次输出，排查原因后另选空目录。

Boot 还依赖本机原始 Android 底包。显示模块包含配套内核的调试路径，须使用主仓 `tools/reproduce/host/` 的隔离构建命令。核对摘要前，构建器将生成的源码链接改指本次导出，并让临时 Makefile 在隔离环境外拒绝执行，避免误读旧工作区。构建不连接、启动或刷写设备。
