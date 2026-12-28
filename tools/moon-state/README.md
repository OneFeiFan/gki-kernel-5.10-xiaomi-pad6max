# 同一次启动内核的只读快照

在受控设备上，使用已有权限的 shell。前后各采一次，期间保持同一组开关、交换设备、压缩算法和写回策略。这个脚本不启用策略、不写 sysfs、不发起预读，也不刷机。没有读取权限时不改权限。

~~~sh
adb shell -T sh < tools/moon-state/collect.sh > before.txt
# 在设备上执行需要观察的操作
adb shell -T sh < tools/moon-state/collect.sh > after.txt
python3 -B tools/moon-state/compare.py before.txt after.txt
~~~

- 用启动标识、内核版本和运行时间拒绝跨启动、重叠或逆序的采样。统计中的主开关、厂商回调、交换配置发生可见变化，或累计值下降时停止比较。若期间曾重置、切换后又切回、计数已追平或有其他负载，仍需人工丢弃这组样本。采集跨多个文件，各行不是同一时刻的原子快照。
- `?` 表示缺失或不可读。`-` 表示不计算差值，包括配置、占用量和仅一侧有值的字段。未出现的字段没有证据。`delta` 是后值减前值。内存 PSI 单位为微秒，`bd_stat` 为 4 KiB 单位。这里按 yudi 的 9 列 `mm_stat`、4 列 `io_stat` 和 3 或 6 列 `bd_stat` 解释，其他列数拒绝解析。保留的原始文件有启动标识，分享前去除。
- `yudi_sched` 只保留 Binder 汇总，过滤进程明细。`reclaim.N` 是节点 N 的异步文件页统计。`bio` 是进入指定交换写入路径的次数。`look` 是反向映射时对页表访问位的抽样。`backing` 和 `active` 仅报告后备绑定及交换是否活跃，后者按 `/proc/swaps` 中的设备末段名识别，别名可能导致漏判。采集不读取遍历全部槽位的空闲统计。
- `ready` 不能当作完成量，`bd_writes_4K` 不区分写回命令，`samples` 不区分回收来源。应用预读的实际触发次数、返回值和延迟只能由调用方记录。如何区分命中与收益见[待办与验证条件](../../docs/moon-todo.md)。

`python3 -B tools/moon-state/test_compare.py -v` 用临时文件模拟接口和异常，离线执行，不访问设备。

新增的 `policy.*` 对应 `/proc/yudi_page_policy`，包含 56 的邻页命中和实际激活，以及 57 的共享页保留和激活。`reclaim.N` 还记录 58 的专用线程可用状态、各调度请求的实际执行与跳过次数、恢复异常和回退。两份快照之间开关、厂商接管状态、线程可用性或队列限制变化时拒绝比较。各项计数和路径见[内存策略开关](../../patches/fixes/README.md#内存策略开关)。

`slab.N` 对应 `/proc/yudi_async_slab` 中节点 N 的异步 Slab 统计，`iorap` 对应 `/proc/yudi_iorap` 的冷启动清单汇总。只读取计数，不操作设备节点、不采集包名或路径。`busy` 为瞬时状态，`completed` 表示扫描结束，`delivered` 表示非空清单交付。两者都不能证明性能提升。
