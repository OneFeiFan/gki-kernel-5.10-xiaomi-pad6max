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

固定容量选择页版在 16 GiB yudi 上实测，`recovery_a 55739d3c`、`boot_a 6d102e83` 和 `kit-251d6ab3363b6f83` 配套，成功预留并领取 12,608 MiB。只有切回早期临时菜单时才需要换回原版恢复镜像及其配套内核和桌面包。

### 精简宿主

容量写作 `12608+` 时，内核在设备树保留区和 CMA 确定后提前选择连续段。扩容池按 128 MiB 对齐，最小为 12,672 MiB。

~~~sh
JOBS=12 bash "$GKI/patches/rec-exclusive/build.sh" "$W/kernel" 12608+ "$W/recovery-choice.img"
~~~

| 改动 | 节省 |
| --- | --- |
| 池内所有页共用一份 2 MiB 的 `struct page`，见 `fki_fox_vmemmap()` | 约 195 MiB |
| 池的线性映射改用大块，不再逐页建表 | 约 25 MiB |
| `swiotlb` 由 64 MiB 减为 8 MiB | 56 MiB |
| 缩小面板校正、显示等部分 CMA 区。保留 `mem_dump_region`、Wi-Fi、解密、音频及未列出的区域 | 16 GiB yudi 的 CMA 总量由 1,096 MiB 降到 280 MiB，减少 816 MiB 专用预留，不能直接折算为池增量 |

放不下 12,672 MiB 时退回原来的预留方式。仅对识别出的橙狐生效，不带 `+` 的构建与普通 Android 启动不变。

原补丁记录了 2026-12-31 在 QEMU 中用 16 GiB 内存、相近的专用区和固件占用对比。原方式的池为 12,608 MiB，宿主 MemTotal 减 CMA 为 1,778 MiB，MemTotal 2,874 MiB，平板实测为 2,919 MiB。精简方式为 13,056 MiB 和 1,862 MiB。共用的 `struct page` 用 `vm_insert_page`、`pin_user_pages`、`dma_map_sg` 在 64 个分区的 4,096 页上由三个进程并发使用，内容、地址和引用计数正确，内核无告警。该轮虚拟机未清零或交付整个池。

2027-01-01 实机首轮将 `mem_dump_region` 从 48 MiB 缩到 4 MiB，`msm_mem_dump` 在初始化时申请约 41 MiB 失败（-12），随后 CNSS 四次无法建立转储表（-22）。保留该区的设备树原值。用 `dmesg | grep FKI_FOX1` 核对 `cma=mem_dump_region kib=49152 kept_kib=49152`，同时确认 CNSS 探测成功。

修正版 `boot_a ca17d858` 配 `recovery_a 55739d3c` 及 `kit-a04be911459f16a0` 实测通过上述检查。XNU 连续领取 13,184 MiB，CNSS 探测和校准成功，`wlan0` 已创建。早期 12,608 MiB 配对 `boot_a 6d102e83` 与 `kit-251d6ab3363b6f83` 已退役。

### 固定 Linux 的份额，池可以分段

2027-01-01 的五阶段实机记录中，从空闲到网页与 4K 视频重叠，237 秒内 MemAvailable 在 1,287 至 1,323 MiB 之间，GPU 故障为零。宿主用量基本不随负载变化，因此改为固定 Linux 的 MemTotal，其余全部交给访客：

~~~sh
bash patches/rec-exclusive/build.sh "$W/kernel" 12608+2048 recovery.img    # Linux 留 2,048 MiB
~~~

`+` 后省略时为 2048，可取 1536 至 3072，须为 64 的倍数。内核收集 4 GiB 以上所有不小于 512 MiB 的连续段，按 128 MiB 对齐，从大到小取用，最多四段。`exclusive_mb` 为总量，`exclusive_runs` 按地址列出各段。`fki_fox_claim(0, ...)` 依次交出各段，单段时原调用方式不变。

2027-01-01，16 GiB 实机使用 `12608+2048` 构建的 `boot_a 95e949c6`、`recovery_a 55739d3c` 与 `kit-1579ce06ba0c66a7`。橙狐下 `exclusive_runs=512,13184`，`exclusive_mb=13696`，宿主 `MemTotal=2119456 kB`。macOS 进入桌面，`hw.memsize=14361296896`，与 FKI 交付总量一致。普通 Android 路径仅做 QEMU 回放。回退须成对恢复 `boot_a ca17d858` 与 `kit-c7324aa32b3ab677`。

**1,536 MiB 目前不可用。** 橙狐退出前另占约 250 MiB，启动阶段余量不足。

在 QEMU 中用两段共 2,432 MiB、中间相隔 512 MiB 的池启动真实的托管 XNU。访客报告 2,432 MiB，写入并读回 2,700 MiB 内容全部正确，其中 648 MiB 经过压缩，随后正常停机并卸载模块。16 GiB 布局下两段池的共用 `struct page` 测试通过。该压缩读回用例仅在 QEMU 中运行。
