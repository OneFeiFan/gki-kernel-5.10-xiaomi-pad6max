# 更新日志

版本号 rN 是内核的构建序号。只有发布到 Releases 的版本可以下载，其余只在维护者本地构建和测试。

## r17（2026-11-01，本地构建）

- 补丁按功能合并：103 个合并为 48 个（通用 46 个，小米 2 个），编号与目录顺序一致。合并前后的源码完全相同。新旧编号对照见 [patches/RENUMBER-r17.md](https://github.com/OneFeiFan/gki-kernel-5.10-xiaomi-pad6max/blob/fc0dfd53e5c2d0d140e3d3d88a7885e84686f4d1/patches/RENUMBER-r17.md)。
- le9uo：触发 OOM 兜底时，如果匿名页无法换出（没有可用的 swap，或本次回收不允许换出），只扫描文件页。

验证：48 个补丁重放后的源码与合并前一致；7298 个导出符号无缺失，CRC 无差异，vendor_boot 和 vendor_dlkm 的 670 个模块全部可以加载。设备已刷入 r17 并正常开机。r17 未发布到 Releases。

## r16（2026-11-01，本地构建）

r8 至 r16 是 2026-10-31 到 11-01 之间的连续本地构建，这里合并列出。

新增：

- RCU 惰性回调：空闲时合并 RCU 回调以减少唤醒。默认关闭，可在运行时打开。
- TEO 空闲调度器：回移 2021 至 2024 年的上游改进。默认的空闲调度器仍是厂商的 `qcom-cpu-lpm`。
- binder：用位图查找描述符，进程间通信更快。
- 内存分配：为 kernfs、cgroup、dma-buf 和 sync_file 的高频小对象建立专用缓存；整页复制和清零改用 `copy_page()` 与 `clear_page()`；Sultan Alsawaf 的一组减少小块分配的优化。
- 缩短 `synchronize_rcu()` 的等待时间。
- 长按电源键 2 秒时同步文件系统，避免强制重启丢失数据。

修正：

- ADIOS：去掉错误设置的 `ELEVATOR_F_MQ_AWARE`；请求完成时跳过 flush 和 FUA 请求；修正一处空指针。
- zram：压缩缓冲区不再要求物理连续的内存，内存碎片多时也能分配成功。
- le9uo：保护阈值把所有扫描目标清零时，按优先级重新扫描，避免回收卡死。
- f2fs：10 个上游修正。
- TCP cubic：HyStart 的轮次判断，以及 BIG TCP 下的 ACK 延迟估计。
- cpuidle：有任务待运行时不进入空闲；挂起期间保留 cpuidle；减少 s2idle 期间的无效唤醒。
- SCSI 错误恢复改用 `call_rcu_hurry()`，不受 RCU 惰性回调影响。

验证：7298 个导出符号无缺失，CRC 无差异，vendor_boot 和 vendor_dlkm 的 670 个模块全部可以加载。设备正常开机，RCU 惰性回调的开关可以正常切换。

另有 r15，是用三星 SSG IO 调度器做的测试镜像。短测没有稳定的收益，顺序写还慢了约 18%，因此没有并入默认补丁。

## r7（2026-10-31，本地构建）

- 内存冻结：`mfz_enable` 默认值改为 1，与小米原厂驱动一致。在此之前，为冻结应用预留的写回空间实际没有生效。
- 修正 memcg 控制文件的注册位置。小米源码把注册写在了 `return 0` 之后，导致这些文件一直不出现。

## r6（2026-10-31，本地构建）

- zram 改为内建，由本仓库维护。原厂的 zram.ko 和 zsmalloc.ko 不再加载。
- 移植小米的内存扩展（ExtM）：分批写回、按时间老化、优先写回低压缩率的页。
- 移植小米的内存冻结（MFZ）：按 memcg 给冻结应用的页打标，为它们预留写回空间。
- 基线升级到 ACK `8059ae2`（2026-10-24）。

## r4（2026-10-30，本地构建）

- zstd 升级到 1.5.7。
- 加入 Kcompressd：kswapd 把匿名页的压缩交给专门的线程，回收线程不再被压缩拖慢。

## r3（2026-10-30，已发布）

最后一个公开发布的版本，包含 r1 以来的全部初始功能：

- 容器所需的 cgroup、网络、存储功能，CFS 带宽，checkpoint/restore；
- NTSync、futex_waitv、epoll_pwait2；
- BBRv3、ADIOS、le9uo、LZ4K/LZ4KD；
- boot 镜像的 ramdisk 改用 Google GKI 认证镜像，boot 头部的系统版本和安全补丁级别沿用原厂值。
