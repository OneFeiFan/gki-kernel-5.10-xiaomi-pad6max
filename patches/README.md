# yudi 内核补丁

固定基线为 ACK `android12-5.10-lts` 的 `8059ae219630120955ce6281668ffa709fd87521`，Linux 5.10.272。下面的树 ID 覆盖全部源码内容、路径、符号链接和 Git 文件模式。

| 目标 | 清单 | 完整导入后的源码树 |
| --- | --- | --- |
| `generic` | [series](series) 的 59 个通用补丁 | `f2545102b9ea16eb087e81a0b0f50770173d0063` |
| `android` | [series.xiaomi](series.xiaomi) 在 59 个通用项后追加 0047、0048，共 61 个 | `2eaa32fda05643fb9672a89502f46d6b48567141`，即 r17 发布树 |
| `fki` | 上述 61 个补丁，再叠加同仓 FKI pre.2 的宿主补丁 | `184047967221470b04117d2280283edbbb1ad917` |

上表用于复现旧版本。当前 `source/` 还包含[修复清单](fixes/README.md)中的 01 至 07。新版本请用 `python3 -B tools/patch_series.py android --fixes` 或 `python3 -B tools/patch_series.py fki --fixes`。FKI 在 pre.2 的基础上应用 01 至 08。两种模式均先校验上表相应的完整树，再核对修复后的树。

## 验证和导入

从 `pad6max` 仓库根目录运行 [patch_series.py](../tools/patch_series.py)。该工具在临时 Git 索引中读取工作区的补丁，检查编号、依赖、邮件内容和每个完整系列的树 ID。第一处失败立即退出。不会切换分支、写入当前索引或创建提交。只想验证时省略 `--export`。

~~~bash
work=$(mktemp -d)
python3 -B tools/patch_series.py generic
python3 -B tools/patch_series.py android --export "$work/android-src"
python3 -B tools/patch_series.py fki --export "$work/fki-src"
~~~

有独立的 ACK Git 仓库时，给命令追加 `--ack-repo /path/to/common`。工具直接读取锁定提交，无需切换 ACK 工作区。未指定时，工具从本仓库 r17 发布提交的 `source/` 和该提交自带的历史补丁还原 ACK，先核对基线树 `8a63873942a7292cc9b72a7afa8c3dfcbd50be1c`，再正向应用当前补丁。两条路径都不需要旧镜像。FKI 追加补丁只从固定提交 `82bdfaa28` 读取一次。浅克隆请先取回 r17 与 pre.2 所需的 Git 对象。

`--export` 只接受尚不存在的仓库外目录，输出完整内核源码。要直接从补丁编译和检查产物，使用[构建说明](../docs/building.md)里的 `--from-patches`。

### 选取部分功能

`--only` 后填写实际编号。工具按清单排序，缺项时会报出依赖，便于调用者明确选择功能范围。FKI 只接受完整组合。

~~~bash
python3 -B tools/patch_series.py generic --only 0025 --export "$work/zstd"
python3 -B tools/patch_series.py generic --only 0001b 0004 0005 --export "$work/network"
python3 -B tools/patch_series.py android --only 0001b 0014 0015 0016 0017 0047 0048 --export "$work/extm"
~~~

部分组合只验证导入条件，没有对应的整树发布摘要。构建后使用同样的 `--only` 列表运行 [check_patch_build.py](../tools/check_patch_build.py)。导入成功本身不能证明配置、厂商模块或实机兼容性。

## 依赖与边界

机器可读规则见 [series.json](series.json)。工具只读取当前补丁的 `Depends-On`，忽略历史说明中引用的旧依赖。下面的前置关系按传递依赖执行。

| 选择 | 需要 | 原因 |
| --- | --- | --- |
| 改动 `gki_defconfig` 的功能补丁，0001a 除外 | 0001b | 功能选项和注释位于原厂锚点后，不能通过原始 `savedefconfig` 逐行比较。0001a 独立控制 ThinLTO |
| 0005 | 0004 | `NET_CLS_CGROUP` 会选中 `CGROUP_NET_CLASSID`。单独启用会改变 `css_set` 和 `cgroup` 布局。0004 把四个新增控制器放在扩展区，必须保留四个开关 |
| 0009 | 0008 | 两者共享系统调用表的上下文 |
| 0016 | 0014、0015 | 完整的内建 zram 和压缩算法组合 |
| 0017 | 0016 | 启用内建 zram 写回 |
| 0042 | 0041 | 依赖前一项的 f2fs 映射修改 |
| 0047 | 0016、0017 | ExtM 使用内建 zram 和写回 |
| 0048 | 0047 | 同一驱动的内存冻结策略，还要求 `MEMCG` |

0025 已移除 `lib/Kconfig` 对 0015 的上下文依赖。0046 保留 RCU 的成组改动，实际运行还要配置 `rcu_nocbs` 和对应开关。0005 中 `IP_VS_PE_SIP=y` 是 r17 沿用的配置请求，因 `NF_CONNTRACK_SIP` 关闭而未生效。校验要求这两项在最终配置中都关闭。若要改变 SIP 行为，请在下一版更新源码、依赖和目标摘要。

## 编号与维护

r17 发布时按功能从 103 个补丁归并为 48 个。当前仅将四个混合编号细分，保留其他编号，见[编号对照](RENUMBER-r17.md)。对应同一个驱动或必须共同维护 ABI 的改动仍放在一起。f2fs 修正保留独立编号，方便后续 ACK 基线吸收。

新增或删除补丁时，同步修改系列、依赖表、下方列表、测试和 `source/`。检查源树差异，再为新基线或新版本明确更新锁定值。旧发布的时间清单和镜像摘要只适用于原版本。详细步骤见[验证说明](../docs/verification.md)。

## 列表

| 序号 | 补丁 | 内容 | r16 编号 |
| --- | --- | --- | --- |
| 0001a | `00-platform/0001a-thinlto.patch` | ThinLTO 构建配置 | 0001 |
| 0001b | `00-platform/0001b-defconfig-policy.patch` | 按功能保留 defconfig 的插入位置，改用解析后配置检查 | 0001 |
| 0002 | `00-platform/0002-platform-task-user-abi.patch` | task_struct/user_struct 的 KABI 占位；PID_NS、SYSVIPC、POSIX_MQUEUE、IPC_NS、USER_NS、DEVTMPFS | 0002 |
| 0003a | `00-platform/0003a-ksm.patch` | KSM | 0003 |
| 0003b | `00-platform/0003b-btrfs.patch` | Btrfs 与 POSIX ACL | 0003 |
| 0003c | `00-platform/0003c-tmpfs-acl.patch` | tmpfs 扩展属性与 POSIX ACL | 0003 |
| 0004 | `01-container/0004-cgroup-devices-pids-net-cls-perf.patch` | cgroup MAIN/EXT 拆分；devices、pids、perf、net_cls | 0004 |
| 0005 | `01-container/0005-container-networking.patch` | 容器网络，含 netns_ipv4 的 l3mdev 布局和断言；nftables、bridge netfilter、IPv6 NAT、IPVS/SCTP、隧道、虚拟网卡、tc | 0005 |
| 0006 | `01-container/0006-block-throttling-abireserve.patch` | blk-throttle 状态放进 KABI 预留位，本地实现；BLK_DEV_THROTTLING | 0006 |
| 0007 | `01-container/0007-checkpoint-restore-ipc-next-id.patch` | ipc next_id 放进独立的表，本地实现；CHECKPOINT_RESTORE、UNIX/PACKET/NETLINK_DIAG、FHANDLE | 0007 |
| 0008 | `02-wine/0008-epoll-pwait2.patch` | epoll_pwait2 回移（上游提交 7cdf7c20e971 等） | 0008 |
| 0009 | `02-wine/0009-futex-waitv.patch` | futex_waitv（64/32 位）回移；更新 syscall 表，`__NR_syscalls` 到 450 | 0009 |
| 0010 | `02-wine/0010-ntsync.patch` | NTSync 驱动；NTSYNC | 0010 |
| 0011 | `03-memory/0011-le9uo.patch` | le9uo 工作集保护；硬水位把扫描目标全部归零时的 OOM 兜底（不能换出时只填充文件页链表） | 0011、0033 |
| 0012 | `03-memory/0012-kcompressd.patch` | Kcompressd：kswapd 把匿名 zram 页交给 per-node 线程异步压缩；状态放独立数组，`pglist_data` 不动 | 0012 |
| 0013a | `04-security/0013a-dcache.patch` | dcache 修正 75f4197f1e11 | 0013 |
| 0013b | `04-security/0013b-overlayfs.patch` | overlayfs 修正 a1e0eb8f55cf | 0013 |
| 0013c | `04-security/0013c-cpuset.patch` | cpuset 修正 e06b678e3b4e | 0013 |
| 0013d | `04-security/0013d-netfilter-log.patch` | netfilter 日志器退出顺序修正 33d1469b0124 | 0013 |
| 0014 | `05-storage/0014-lz4-armv8.patch` | lib/lz4 更新到带 ARM64 NEON 的版本；crypto、f2fs、incfs 调用点适配 | 0014 |
| 0015 | `05-storage/0015-lz4k-lz4kd-codecs.patch` | LZ4K、LZ4K-oplus、LZ4KD 编解码器与 crypto 封装；连同 LZ4HC、842 作为内建压缩算法 | 0015 |
| 0016 | `05-storage/0016-zram-builtin-lz4k-lz4kd.patch` | 内建 zram、zsmalloc、LZO；zram 接线（算法列表、`ZRAM_DEF_COMP`）；内建模块屏蔽名单（`module_blacklist=` 返回 `-EPERM`，内建影子跳过返回 0） | 0016 |
| 0017 | `05-storage/0017-zram-writeback.patch` | `ZRAM_WRITEBACK`（上游写回；小米 PerfInit 用它挂 ExtM 写回设备） | 0017 |
| 0018 | `05-storage/0018-zram-zcomp-vmalloc.patch` | zram 压缩流缓冲区改为 `vzalloc(2 * PAGE_SIZE)` / `vfree`，不再要求 2 页物理连续 | 0032 |
| 0019 | `06-network/0019-tcp-bbrv3.patch` | BBRv3：TCP 基建（rate sample、32 位时间戳、TLP、CE 事件、`tcp_snd_cwnd`）、PLB、BBRv3 本体与 inet_diag 统计、`gki_defconfig`（默认仍是 cubic） | 0018、0019、0020、0021 |
| 0020 | `06-network/0020-tcp-cubic-fixes.patch` | tcp_cubic：HyStart 轮次起点修正；`hystart_ack_delay()` 适配 BIG TCP | 0053、0054 |
| 0021 | `07-block/0021-adios.patch` | ADIOS 3.2.0：blk-mq `limit_depth` 前置（上游 `6259151c04d4`）、调度器本体、修正（去掉错误的 `ELEVATOR_F_MQ_AWARE`，完成请求时跳过 flush/FUA）；默认调度器不变 | 0022、0023、0031 |
| 0022 | `08-power/0022-wq-power-efficient-default.patch` | 默认启用节能的工作队列（`WQ_POWER_EFFICIENT_DEFAULT`） | 0024 |
| 0023 | `08-power/0023-suspend-keep-cpuidle.patch` | 进入 suspend 时不再关闭 cpuidle；Tim Murray `571508da07` | 0052 |
| 0024 | `08-power/0024-s2idle-wakeup.patch` | s2idle：避免过多唤醒尝试；`4b81b6afa1` | 0056 |
| 0025 | `09-lib/0025-zstd-1.5.7.patch` | zstd 升级到 1.5.7；lib/zstd 换成 common/compress/decompress 布局，crypto/f2fs/btrfs/squashfs/incfs/pstore/unzstd 切到新 API；新增 ZSTD_COMMON | 0025 |
| 0026 | `09-lib/0026-page-copy-clear.patch` | 整页复制与清零：zram、zsmalloc、f2fs 的满页 `memcpy` 改 `copy_page`；整页 `memset` 改 `clear_page`（7 个调用点均页对齐）；arm64 `clear_page` 16 字节对齐 | 0075、0076、0077、0078、0079 |
| 0027 | `10-sched/0027-cfs-bandwidth-kabi.patch` | CFS 带宽 kABI 拆分；CFS_BANDWIDTH | 0026 |
| 0028 | `10-sched/0028-sched-micro-opts.patch` | 调度小优化：去掉 idle 循环多余的 barrier；优化 `__calc_delta()`；关闭 NUMA 时编译掉 NUMA 代码 | 0055、0066、0067 |
| 0029 | `11-cpuidle/0029-teo-backport.patch` | TEO 空闲调度器回移（2021–2024 的 16 个上游提交）；默认 governor 仍是厂商 `qcom-cpu-lpm`，由 yudi-tweaks 切换 | 0034、0035、0036、0037、0038、0039、0040、0041、0042、0043、0044、0045、0046、0047、0048、0049 |
| 0030 | `11-cpuidle/0030-idle-entry-fixes.patch` | 空闲入口修正：不在 `__CPU_PM_CPU_IDLE_ENTER()` 内部返回；`need_resched()` 时不进入 idle | 0050、0051 |
| 0031a | `12-misc/0031a-sync-file.patch` | sync_file 调试名优化和 ABI 修正 | 0057、0058 |
| 0031b | `12-misc/0031b-kernfs.patch` | kernfs 写缓冲区分配 | 0059 |
| 0031c | `12-misc/0031c-selinux.patch` | SELinux 上下文缓冲区分配 | 0060 |
| 0031d | `12-misc/0031d-bpf.patch` | BPF map 键值缓冲区分配 | 0061 |
| 0031e | `12-misc/0031e-mbcache.patch` | mbcache 条目创建 | 0062 |
| 0031f | `12-misc/0031f-binder.patch` | binder 调试输出 | 0063 |
| 0031g | `12-misc/0031g-uid-stats.patch` | uid_sys_stats 锁替换 | 0064 |
| 0031h | `12-misc/0031h-kallsyms.patch` | kallsyms 名称查询 | 0065 |
| 0032 | `12-misc/0032-pwrkey-sync.patch` | 长按电源键 2 秒同步文件系统（`INPUT_PWRKEY_SYNC`，配置随补丁）；死机选项未开启 | 0068、0070 |
| 0033 | `13-kmem/0033-kmem-cache-pools.patch` | kmem_cache 池：kernfs open node/file、cgroup cset link、dma_buf attachment、sync_file | 0071、0072、0073、0074 |
| 0034 | `14-f2fs/0034-f2fs-file-offset-overflow.patch` | 文件偏移整数溢出防护；`1b8085235fe9` | 0080 |
| 0035 | `14-f2fs/0035-f2fs-node-info-flags.patch` | node info flags 总是初始化；`87c2b83fe0a0` | 0081 |
| 0036 | `14-f2fs/0036-f2fs-gc-victim-segno.patch` | FG_GC ioctl 标记受害段；`0bdfa4232315` | 0082 |
| 0037 | `14-f2fs/0037-f2fs-negative-nlink.patch` | 损坏镜像负 i_nlink 防 warning；`1f6332872374` | 0083 |
| 0038 | `14-f2fs/0038-f2fs-sync-node-pages-error.patch` | `f2fs_sync_node_pages()` 返回正确错误号；`d94445903c9b` | 0084 |
| 0039 | `14-f2fs/0039-f2fs-ino-xnid-sanity.patch` | ino/xnid sanity check；`ecff54aa20b5` | 0085 |
| 0040 | `14-f2fs/0040-f2fs-extent-info-init.patch` | extent_info 初始化；`07523f7dd95d` | 0086 |
| 0041 | `14-f2fs/0041-f2fs-map-next-extent.patch` | `map->m_next_extent` 修正；`4267734542b0` | 0087 |
| 0042 | `14-f2fs/0042-f2fs-zero-sized-extent.patch` | zero-sized precache extent；`b133c8ad56cb`，依赖 0041 | 0088 |
| 0043 | `14-f2fs/0043-f2fs-truncate-first-page.patch` | truncate 错误路径清首页；`28c17b42a27b` | 0089 |
| 0044 | `15-binder/0044-binder-dbitmap.patch` | binder：用 dbitmap 做 O(1) 描述符查找；新增 `drivers/android/dbitmap.h`；Templar `ba009eabe6` | 0090 |
| 0045 | `16-rcu/0045-rcu-sync-latency.patch` | RCU：GP kthread 的 CPU 提前报告 QS，缩短 synchronize_rcu()；Joel Fernandes `43de808766` | 0069 |
| 0046 | `16-rcu/0046-rcu-lazy.patch` | RCU 惰性回调：惰性核心、开机与挂起计数器、收缩器及其修正、`rcu_barrier()` 与唤醒修正、必须及时执行的调用点（percpu refcount、rcu_sync、`queue_rcu_work()`、`dst_release()`、SCSI EH）、运行时开关 `enable_rcu_lazy`（默认关闭） | 0091、0092、0093、0094、0095、0096、0097、0098、0099、0100、0101、0102、0103 |
| 0047 | `xiaomi/0047-zram-xiaomi-extm.patch` | 小米 ExtM zram：分批写回、按时间老化、低压缩率优先写回、页面寿命与大小统计、SIGUSR1 中止写回；含 memcg 文件注册位置修复 | 0027、0029 |
| 0048 | `xiaomi/0048-zram-xiaomi-memory-freeze.patch` | 小米内存冻结（mfz）写回策略：按 memcg 打标、`mfz_enable`（默认 1）、`mfz_disk_quota`、`mfz_compr_data_size`、`mfz_idle_stat`、`bd_stat` 多三列；memcg 文件 5.10 与 6.6 两套名字 | 0028、0030 |

各功能的说明见 [docs/features.md](../docs/features.md)。r16 的旧编号和新编号的完整对照见 [RENUMBER-r17.md](RENUMBER-r17.md)。
