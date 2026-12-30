# 验证

每次修改补丁后，发布前要通过两类检查：KMI 检查核对内核接口，设备测试确认模块能加载且功能正常。最近一次的结果写在 [CHANGELOG.md](../CHANGELOG.md) 对应版本下。

## 先核对导入结果

[导入工具](../tools/patch_series.py) 按[清单和依赖表](../patches/README.md)检查基线、补丁顺序与完整树。以下命令只运行工具测试和导入校验，不编译内核。最后一条依次核对通用、Android、FKI 三棵树。

~~~sh
python3 -B tools/test_patch_series.py -v
python3 -B tools/patch_series.py fki
~~~

发布构建用 [`--from-patches`](building.md#从补丁重新构建)。工具先检查导入结果与所选提交的 `source/` 是否一致，构建后自动执行下面的检查。需要单独核查已有产物时，传入对应的 `out` 目录。

~~~sh
python3 -B tools/check_patch_build.py android "$work/r17/out"
python3 -B tools/check_patch_build.py fki "$work/fki/out"
~~~

- 检查导入项中新增的 `gki_defconfig` 选项及其最终值，区分内建、模块和关闭。r17 的 SIP 例外见[依赖与边界](../patches/README.md#依赖与边界)。完整系列同时核对项目必选与禁止项。FKI 必须开启 `CONFIG_FKI`，其他系列必须关闭。
- 比对整个 `vmlinux.symvers` 的 SHA-256。普通版使用原厂 5.10.272 基准，FKI 使用 pre.2 的基准。摘要包含导出符号、CRC 和文件顺序。失败时用 `symvers_diff.py` 找出符号差异。
- 通过 GDB 读取 `vmlinux` 的 DWARF，检查 `css_set`、`cgroup`、`ipc_ids`、`netns_ipv4`、`cfs_rq` 和 `task_group` 的大小及指定字段偏移。cgroup 的两个关键偏移分别是 `css_set.cgrp_links` 和 `cgroup.cset_links`。

自选组合在构建后应传入导入时的相同编号。只检查配置时可加 `--config-only`。下面以容器网络组合为例。

~~~sh
python3 -B tools/check_patch_build.py generic "$work/network/out" --only 0001b 0004 0005
~~~

自选模式只检查所选配置以及相关的布局与导出约束，跳过整套功能的必选项。它不保证厂商模块可加载，也不赋予该组合历史发布件的摘要。新基线应先检查上游已包含的改动，明确更新依赖和参考值，再做下面的模块与设备验收。不能用失败构建的摘要直接覆盖基准。

## 检查修复版的运行分支

按照[构建修复版](building.md#构建修复版)准备两个构建目录，保留 `src/common` 和 `out/common/.config`。工具用 ACK Clang 编译两套构建中的原函数或相关代码段，共用源码一致才复用一次检查。传入测试名可只运行受影响的检查。

~~~sh
python3 -B tools/behavior-tests/run.py "$work/fixed-android" "$work/fixed-fki" zram hostcall
~~~

- `cfs`、`bbr3` 和 `keys` 检查未初始化状态清理、有限配额销毁记账、内建算法分配失败回退和双输入设备互不取消。
- `kallsyms` 使用按地址和按名称排列的同一组符号，核对重名、带多级 `$` 后缀、仅别名存在和模块回退。
- `reclaim` 运行内存组选择、工作集水位和实际扫描目标计算，检查无 swap、内存组保护、同容量变更比例、仅活跃匿名页和空列表。`kcompressd` 检查停止等待、拒收、排空和额外页引用归零。
- `async-reclaim` 从 `mm/vmscan.c`、`mm/rmap.c` 与 `mm/internal.h` 提取准入、引用判断、队列和工作函数。检查竞争时保留旧引用、厂商钩子互斥、容量、入队与排空交错、节点停止和失败放回。反向映射锁、实际页面隔离及文件系统回调仍需整机验证。
- `binder` 提取 `drivers/android/binder.c` 中的实际分类、父标记传递、原有优先级选择和新增调度决策。替身检查厂商字段哨兵、同一事务只选择一次、权限拒绝、优先级保留和调度请求失败。设备验收还要核对[完整回复链和计时](../patches/fixes/README.md#binder-同步调度)。
- `zram` 检查 `huge_idle` 交集与旧命令、请求与设备预算、跨批次错误、槽位取消、冻结页释放和计数，以及同块多读和同桶不同块的释放顺序。`adios` 核对直接完成、重新入队和绕过重新入队的记账。
- `zram-bio` 提取实际设备识别、来源分类、队列状态和统计函数。覆盖开关、其他设备、同步标志、Kcompressd 自身、第二个 kswapd、特殊页面与 FIFO 状态，核对统计不改变原队列。替身不提交真实 BIO。
- `hostcall` 检查 FKI 的读写状态、重试、关闭和复制期间取消。测试在复制钩子内模拟旧请求失效和新请求发布。

这些检查用替身控制主机上的分配、队列、锁与 I/O。实机仍需核对驱动加载、真实并发、内存回收和服务端行为。旧版的启动记录不能作为修复版实机结论。

## 内存策略分项验收

[61 至 73 的复核和验收缺口](android-review.md)另列主机用例、设备适用条件和未覆盖场景。

56 至 73 的源码重放不覆盖编译、KMI 或实际收益。两版下次统一构建后运行更新的 `async-reclaim` 主机用例，核对 PTE 边界、受保护的扫描范围、引用衰减、厂商让出、容量、执行器切换、FIFO 间隔、亲和性恢复及创建失败。实机时单独确认每版加载的内核、内存划分、厂商模块及[开关与计数](../patches/fixes/README.md#内存策略开关)。保留原有组合检查，新增项默认关。

- 分开观察 56、57 和两者组合。56 需要同一批内相邻页都有真实访问，对照稀疏访问和顺序提示。57 观察 19 与 20 个有效映射、释放后降回低映射数、仅旧引用和无引用页。看增量、文件页再次读入、直接回收停顿和内存 PSI。短时反复创建单个映射无法验证高共享保护。
- 58 首先只切专用线程，再分别对照亲和性和 FIFO。核对执行次数、跳过次数、线程实际调度策略、批后恢复、工作队列回退、节点停止和隔离页归零。无合格批次时不根据开关推断收益。任何恢复错误均需停止该策略并保留现场。
- 对照 LMKD 和高并发延迟时，固定前台活动、可清理进程集合、初始空闲内存与缓存范围、热状态和并发负载。按阶段对齐 LMKD 时间、内存压力、吞吐量、慢批次占比和映射循环速率。先前不同缓存起点的单轮数据不能证明新策略的因果效果。

### 异步 Slab 和应用冷启动

统一编译两版后，运行 `tools/behavior-tests/run.py` 的 `reclaim async-slab iorap` 用例。主机替身覆盖 Slab 入队、拒绝、关停后的结算，以及预读请求的权限、包名、窗口、范围、位图、容量、清除和低内存返回。真实内核锁、凭据、SELinux、文件系统与服务绑定需要单独核对。

- 59 单独开关。看 `queued` 是否增加，排空后 `queued` 与 `completed` 应一致。确认直接和定向扫描仍同步，关停时没有遗留任务。再看与 09 同开时两个方向的准入拒绝与同步回退、ZRAM 整理、同步回收耗时、PSI、LMKD 和后台留存。只有 `pressure` 等回退计数时，无法证明异步执行收益。
- 60 按[系统配套](moon-todo.md#移植包的预读配套)检查权限、属性和 Binder。64 起首次应观察 `starts/pages/staged`，第二次相同 APK 有交集才应增加 `saved`，后续取到非空清单才增加 `delivered`。确认时间戳检查、实际读量、后续缺页和首帧延迟。区分无采集、未保存、未获取、获取后未读和预读后迅速被回收。核对升级清理、过期及关闭时撤销节点。分开对照，避免与应用热区原型或新回收策略一同改变。

## UID 退出记账回归

统一构建后用 `run.py` 的 `uid` 用例提取实际退出通知、扫描和 I/O 结算函数。主机替身用三个线程模拟两种 UID、扫描中退出、初次登记失败、状态切换、重复读、旧线程可见时删后重建。替身不模拟真实锁等待和任务链表删除。

- 两版分开记录 `/proc/uid_cputime/show_uid_stat` 和 `/proc/uid_io/stats` 的连续快照。测试线程持有确定的 I/O 增量。区分应用写入字节、存储写入、取消写入与 fsync。切到后台前先结清前台，之后重复读不应新增同一批 I/O。
- 覆盖退出通知后仍在任务表、读到一半退出、同桶其他 UID 退出、同 UID 删除再登记。检查旧样本不回流、其他 UID 的数字不变、读者最多重扫一次。另看首次登记失败告警、前后台切换和集中退出时的等待分布。
- 对照宿主 UID 与容器内重映射 UID，检查同一线程在存活和退出两条路径使用同一全局键。验证新建任务不继承标记。删除边界仅在隔离的测试数据上验证，不清空日常设备的真实记账。
- 合并时重新确认 `PFA_UID_ACCOUNTED` 未与上游或厂商使用冲突，核对 KMI、结构布局、锁顺序及调度延迟。模型的序号检查无法替代实际并发验证。

## 文件系统和调度回归

- 用原有 F2FS、Btrfs 和 IncFS 样本读回并逐字节比较。另用一次性测试卷检查短帧、损坏块后的下一块、Btrfs 最后一段和 F2FS GC 失败返回。非 NEON、非 4 KiB 分支与可选配置需单独覆盖。
- 启用与不启用后备设备时分别记录交换标志和 Kcompressd 接收数。用同块并行读、覆盖、丢弃和延迟完成核对数据、父 BIO 状态及占用计数。注入读记录、BIO 和向量申请失败时，检查锁、引用与块占用是否复原。主机替身只覆盖块归属转换。
- 核对 s2idle 唤醒后空闲状态仍可进入，TEO 避开禁用状态。对比有限配额组删除前后静态键，观察普通和延迟 NOCB 回调排空。ADIOS 旋转盘路径需另用适用队列，UFS 上的默认模式不能证明方向更新正确。
- 用合并围栏读取文件名、驱动名、时间线、状态和时间戳，核对中途复制失败后的引用与关闭行为。对新版符号表按原始顺序核对重名地址。再次检查两版 KMI、结构布局和外置模块。

## 优化组合验收

[Moon 后续四项](moon-todo.md)需逐项验证。用[只读快照](../tools/moon-state/README.md)分别记录每组开关和统计差值。52 核对调用方选择、合格槽位、预算、冻结计数和回读。53 核对厂商回调让出、抽样边界与页表锁开销。54 分开记录现有交换路径的来源、批处理与队列容量。应用层只在[预读原型](../tools/launch-hints/README.md)接入后再测。先做单项对照，再比较与文件页回收、Binder 的组合。同一次事件的延迟、缺页、内存压力和实际 I/O 比单个命中数更能说明收益。

第 12 至 15 项的主机检查重点为 `async-reclaim` 的隔离量边界、`binder` 的三钩子组合，以及 `adios` 的私有数据和截止时间组分配失败、屏障放行与合并。第 12 项的逐页判断还要单独观察活跃 LRU 上的相邻页面。让第一项命中、第二项不写结果，第二项应走自己的引用判断。主机替身不模拟实际内核锁和中断。

同一台设备、同一版镜像、系统、模块、屏幕刷新率、温度区间和前台操作下，分别记录以下四组。Android 与 FKI 分开判读。比较顺序需要交错，以免热机或缓存状态刚好与某一开关绑定。先核实设备加载了哪一版，并记录参数及计数增量。测试前让上一组已接收的异步页排空、Binder 事务结束。

| 组 | `vmscan.async_reclaim` | `binder.yudi_sched` | 目的 |
| --- | --- | --- | --- |
| 00 | 0 | 0 | 保留既有补丁，取得同一内核关闭两项策略时的基线 |
| 10 | 1 | 0 | 观察文件页重试 |
| 01 | 0 | 1 | 观察 Binder 同步调度 |
| 11 | 1 | 1 | 检查叠加收益与代价 |

- `/proc/yudi_async_reclaim` 要核对 `provider_allowed`、`online`、`handled`、`reclaimed`、`rejected` 及隔离量。保留直接回收停顿、内存 PSI、文件页重新读入和换出量。后台释放数不计入调用方同步进度。若开启组从未接管页面，不能据此评价重试效果。
- Binder `stats` 要核对 `vendor_hooks`、`requests` 和 `boosts`，以及同步调用延迟、帧时间、实际调度类、回复和线程退出后的恢复、计时字段。标签命中不代表提权。记录 `binder_prio`、`binderinfo`、WALT 和其他调度模块，避免同时切换策略。FIFO 执行时间与 CFS 配额不是同一套计费，另看普通任务的等待和功耗。
- 冻结 le9uo 水位、swap、ZRAM 算法、`backing_dev`、写回预算和块设备实际调度器。Kcompressd 只接收符合条件的匿名换出。先确认设备是否支持 `rw_page`，再判断实际走了页级或 BIO 路径。不能因为都存在异步队列就断言同页被处理两次。ADIOS 只有实际被选中时才影响 I/O。
- 比较同一场景同一指标。对越小越好的时延 T，组合比最佳单项更好要求 `T11 < min(T10, T01)`。若两项单独都有收益，按绝对时延减少量判断是否达到相加，检查 `T10 + T01 - T00 - T11` 是否非负。先报告各组原始值和波动，接近噪声时保留未定。不同量纲或百分位的改善不能直接相加。
- 若无实际命中、回退异常、计数不闭合或出现持续卡顿，先定位功能问题。组合没有稳定优于最佳单项，或增加明显的尾延迟、发热、能耗、写回量时，保留更简单的组合。关掉运行开关仍有内建对象和少量代码开销，不能替代与整套移植前镜像的版本对照。

## 核对 Android 和 FKI 源码

从完整克隆执行以下检查。第一条命令读取[补丁清单](../patches/series.json)固定的 Android r17 和 FKI pre.2 提交，将宿主补丁应用到临时索引中，再对比整棵源码树。后两条命令分别重放开发版修复。

~~~bash
tools/check-fki-source.sh
python3 -B tools/patch_series.py android --fixes
python3 -B tools/patch_series.py fki --fixes
~~~

要检查其他配套历史提交，可向第一条命令依次传入 Android 和 FKI 提交号。FKI 提交须包含对应的 `patches/yudi-fki-gki-5.10.272.patch`。`codex/yudi-fki-rec` 上的实机源码另含 REC 内存改动，按该分支的构建说明核对。

## 核对构建产物

[固定构建入口](building.md) 在编译后记录 Image、vmlinux、符号表和配置的 SHA-256。默认 FKI pre.2 和 `android-r17` 还会按仓库内的发布摘要校验，摘要不符时命令退出失败。普通 `android` 模式和其他 FKI 提交可用第一次留存的清单核对后续同条件构建。保留失败目录的 `build.inputs` 和 `build.log`，先检查提交、源码树、三条路径、时间和工具版本。

从仓库根目录按已构建的版本选择命令。第一条检查同次输出是否完好，后两条分别对照独立的发布记录。

~~~bash
repo=$PWD
(cd "$work/android" && sha256sum -c outputs.sha256)
(cd "$work/r17" && sha256sum -c "$repo/tools/repro/android-r17.sha256")
(cd "$work/fki" && sha256sum -c "$repo/tools/repro/fki-pre2.sha256")
~~~

主内核的 GNU Build ID 用 `readelf -n "$work/r17/out/dist/vmlinux"` 查看。Image 内还包含 vDSO 的标识，搜索第一个 GNU 标记可能读到其他组件。内核摘要校验只涵盖清单列出的文件。boot 还依赖启动头、ramdisk 和设备配套数据。

## 核对配套 boot

单独的内核构建不需要 boot 镜像。完整打包还需要原配 ramdisk，FKI 需要对应的启动头、配套数据及内存划分。请在空目录中准备好 `noroot.ramdisk`、`ksu.ramdisk` 和 `fki-base.img`。前两份是原版已经压缩的 ramdisk。后者是与 pre.2 配套的 16 GB 设备基础镜像。相关私有材料不随源码发布。

下例从仓库根目录执行，`kit` 指向上述目录。`work` 和 `ACK_ROOT` 沿用构建说明。使用两个版本的**新编内核**，按[发布清单](../tools/repro/boot.sha256)检查三个结果。

~~~bash
set -eo pipefail
repo=$PWD
mkdir "$work/boot"
(
    cd "$work/boot"
    for flavor in noroot ksu; do
        python3 -B "$ACK_ROOT/tools/mkbootimg/mkbootimg.py" --header_version 4 \
            --kernel "$work/r17/out/dist/Image" --ramdisk "$kit/$flavor.ramdisk" \
            --os_version 12.0.0 --os_patch_level 2025-09 -o "yudi-$flavor.img"
    done
    python3 -B "$repo/tools/bootimg_extract.py" "$kit/fki-base.img" fki-base
    python3 -B "$repo/tools/bootimg_repack.py" "$kit/fki-base.img" fki-base/ramdisk \
        yudi-fki-pre2.img "$work/fki/out/dist/Image"
    sha256sum -c "$repo/tools/repro/boot.sha256"
)
~~~

## KMI 门禁

设备上的驱动模块是按原厂内核编译的二进制文件，它们依赖的导出符号和 CRC 必须保持不变。脚本在 `tools/`，说明见 [tools/README.md](../tools/README.md)。

```sh
# 从内核 Git 仓库根目录运行，work 沿用构建步骤中的临时目录
OUT="$work/android/out"
BASE=../kernel-sources/work/baselines/baseline-272
VENDOR=../kernel-sources/work/images
python3 tools/symvers_diff.py "$BASE/vmlinux.symvers" "$OUT/common/vmlinux.symvers"
python3 tools/crc_scan.py "$OUT/common/vmlinux.symvers" "$VENDOR/vendor_boot/root/lib/modules" "$VENDOR/vendor_dlkm/modules"
python3 tools/check_config.py "$OUT/common/.config"
python3 tools/abi_layout_check.py "$OUT/dist/vmlinux"
```

FKI 用 `OUT="$work/fki/out"`，与目标 FKI 版本的 `Module.symvers` 对照，并核对配套模块需要的导出。示例中的 `BASE` 和 `VENDOR` 指向仓库外的本机材料。在其他环境按实际位置调整。

- `BASE`：用同一套构建环境编译未打补丁的基线，得到基线的 `vmlinux.symvers`。
- `VENDOR/vendor_boot/root/lib/modules` 和 `VENDOR/vendor_dlkm/modules`：从设备的 `vendor_boot` 和 `vendor_dlkm` 分区取出的模块，不随仓库发布。
- `abi_layout_check.py` 默认使用 `pahole`。也可使用 `python3 tools/abi_layout_check.py --gdb "$OUT/dist/vmlinux"`，通过 GDB 读取同一组结构体的 DWARF 信息。

通过的标准：

- 导出符号没有缺失，CRC 没有变化；
- 两个分区的模块在内核符号表中能查到的 CRC 均匹配。模块间提供的符号需另查；
- `check_config.py` 列出的必需选项都在；
- `cfs_rq` 等关键结构的大小和字段偏移与原厂一致。

新增的导出符号会被 `CONFIG_TRIM_UNUSED_KSYMS` 裁掉，正常情况下不会出现在 `vmlinux.symvers` 里。

## 设备上的测试

测试程序和检查脚本是维护者本机的工具，不随仓库发布。NTSync 的测试来自上游 selftests，futex 和 epoll 的测试来自内核 selftests，交叉编译成 arm64 后推到设备上运行（需要 root）。

```sh
sh /data/local/tmp/verify_yudi_kernel.sh
/data/local/tmp/vt_tests/ntsync_test
/data/local/tmp/vt_tests/ntsync_owner_test
/data/local/tmp/vt_tests/futex_waitv_test
/data/local/tmp/vt_tests/epoll_wakeup_test
```

期望结果：

| 测试 | 期望 |
| --- | --- |
| NTSync | 11/11，owner 2/2 |
| futex_waitv | 7/7 |
| epoll | 63/63 |
| zram | 每种压缩算法写入 32 MB 再读回，内容一致 |
| CFS 带宽 | 限制为 20% 时，`nr_throttled` 持续增长 |

v6.18 的 NTSync selftests 把 `stress_counter` 改成了 `volatile`，交叉编译时用这个版本。

### 检查脚本的两个误报

- **ipvlan**：脚本在同一个 dummy 设备上先建 macvlan，再建 ipvlan。两者都要在下层设备上注册接收处理函数，而一个设备只能注册一个，所以 `ip link add` 必然报 `Device or resource busy`。换一个独立的 dummy 设备就正常。
- **BBRv3 诊断信息**：设备自带的 `ss` 版本太旧，不解析 BBR 的信息。在 Termux 里 `pkg install iproute2` 后运行 `ss -tin`，能看到 `bbr:(bw:...,mrtt:...,pacing_gain:...,cwnd_gain:...)`。

## 改动类型对应的额外测试

| 改动 | 额外要测的 |
| --- | --- |
| 挂起、空闲、RCU 相关 | 拔掉 USB 和充电线待机 8 小时，比较掉电，并检查 `/sys/power/suspend_stats` 的失败次数 |
| 内存回收、zram | 打开大量应用制造内存压力，检查 `/proc/vmstat` 的回收和换出计数，以及有没有 OOM |
| 网络 | 反复开关 Wi-Fi、移动数据和热点，反复创建和销毁容器的网络命名空间 |
| 存储、文件系统 | 大文件顺序读写和小文件随机读写；f2fs 改动后检查 `dmesg` 有无报错 |

连着 USB 时设备不会进入挂起，待机测试的数据无效。
