# 为原生 macOS 准备 FKI

使用 Linux 或 WSL，安装 bubblewrap、Git、Python 3、GNU Make。将 `GKI` 指向本分支，`MAC` 指向配套 macOS 主仓，`ACK_ROOT` 指向原配套 ACK 5.10 的构建工具和预编译工具链目录。需要 `build/`、`prebuilts/`、`prebuilts-master/` 和 `tools/`。LLVM 采用 r416183b。上游工具链不随仓库分发。

~~~sh
set -eu
umask 077
export ACK_ROOT
ACK="$MAC/out/native-fki/ack"
JOBS=12 bash "$GKI/tools/reproduce-fki.sh" "$MAC" "$ACK"
~~~

请使用新的输出目录。[构建入口](../tools/reproduce-fki.sh)通过 [prepare-build.sh](../tools/prepare-build.sh) 直接导出 Git 中已合入内存分配改动的完整 `source/`。它固定源码时间戳 `1796832828`，核对[工具链](../patches/rec-fit/toolchain.sha256)、源码树和 FIT 回执。构建的外层隔离环境中只挂载原始构建工具、主仓内核配方和本次导出，网络关闭。内核脚本和相关头文件来自主仓的 `tools/boot-menu/memory/fit/`。

内核配置里的 `CONFIG_UNUSED_KSYMS_WHITELIST` 含绝对路径。直接在其他路径构建可以得到相同的符号表，却会改变配置、构建 ID 和 Image。构建入口把新输出临时挂载到编译器预期的位置，并不读取同名宿主目录。编译后须通过 [5 项摘要](../patches/rec-fit/kernel.sha256) 核对。失败时保存 `compile.log` 及当次输出，排查原因后另选空目录。

Boot 还依赖本机原始 Android 底包。显示模块包含配套内核的调试路径，须使用主仓 `tools/reproduce/host/` 的隔离构建命令。核对摘要前，构建器将生成的源码链接改指本次导出，并让临时 Makefile 在隔离环境外拒绝执行，避免误读旧工作区。构建不连接、启动或刷写设备。

## 橙狐独占构建

16 GiB yudi 已验证 12,608 MiB 独占池。沿用上面的工具链和环境变量，宿主模块还需要主仓的 LLVM 14 构建环境。目标目录必须是仓库外的新路径。

~~~sh
W="$MAC/out/fox-exclusive"
JOBS=12 bash "$GKI/patches/rec-exclusive/build.sh" "$W/kernel" 12608
JOBS=12 bash "$MAC/tools/reproduce/host/display-modules.sh" --exclusive "$W/kernel" "$W/modules"
~~~

[构建入口](../patches/rec-exclusive/build.sh)先导出同一份固定源码，再用 [project.py](../patches/rec-exclusive/project.py) 和 [fki_fox.h.in](../patches/rec-exclusive/fki_fox.h.in) 修改本次导出。默认源码树和 FIT 回执保持原样。只有机型、内存盘指纹和宿主余量均满足条件时才预留。普通 Android 启动不预留。旧固定划分、FKI 的 CMA 预留及旧共享设备已从独占构建移除。匹配的模块通过新增的 `fki_fox_claim` 领取整段，用 `fki_contig_free` 释放持有权。

本次内核输出的摘要在 `$W/kernel/kernel.sha256`。构建路径会影响配置与内核标识。原版橙狐的首轮实机记录对应内核 build ID `d2a4365189e05ba839f122a5925db496b7c01767`、boot_a `2ec1b2c8a115` 和 `kit-86d8a69be0c0ff6e`。按主仓 `tools/boot-menu/memory/exclusive/README.md` 配对启动镜像、模块及桌面包。独占构建与普通构建各自使用配套的启动包，回退也要成对进行。

### 更换恢复镜像

独占预留只在识别出特定的恢复镜像时启用。镜像改变后，把它作为第三个参数传入，由 [fox.py](../patches/rec-exclusive/fox.py) 读取内存盘长度、摘要和开头字节。

~~~sh
JOBS=12 bash "$GKI/patches/rec-exclusive/build.sh" "$W/kernel" 12608 "$W/recovery-choice.img"
~~~

省略第三个参数时使用模板中的原版指纹。传入镜像时，输出目录的 `fox-ramdisk` 记录其内存盘指纹，供主仓的 `replay.py` 和 `pair.py --selector` 核对。

选择页版在 16 GiB yudi 上实测，`recovery_a 55739d3c`、`boot_a 6d102e83` 和 `kit-251d6ab3363b6f83` 配套，成功预留并领取 12,608 MiB。回退时同时恢复原版镜像、内核和桌面包。
