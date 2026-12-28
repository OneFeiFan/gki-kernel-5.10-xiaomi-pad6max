# 应用自进程热区预读原型

应用在前台主动登记自己有权使用的连续整页区域，准备好后只提交一轮 `madvise(MADV_WILLNEED)`。没有默认启用、守护进程、内核接口变更或远程进程操作。代码只依赖 C11 和 Android/Linux libc。把 `launch_hints.c` 作为 C 源加入应用，C++ 可包含 [launch_hints.h](launch_hints.h)。

## 生命周期

1. 每次前台事件创建一个 session，选择整页的非零预算，最多 1 MiB。设备页长取自 `sysconf(_SC_PAGESIZE)`，须整除 64 KiB。复用已有应用工作线程，避免从 UI 线程同步预读。应用负责频控，同一次启动不要重复创建会话。
2. 在应用明确识别的访问点调用 `yudi_launch_record`。范围必须完全属于应用，仍然可读，页对齐且没有空洞。优先选择应用独占管理的匿名或文件映射，不要向外取整普通堆对象、提交共享堆整页、使用标签地址或扫描进程映射。每个范围使用非零、随生命周期递增且不复用的 ID。相同 ID 和范围再次登记会累加命中，不同 ID 不得重叠。最多 32 段。
3. 调用 `yudi_launch_run` 时，在所有者的生命周期锁或等价的独占权下，按 ID 返回当前仍获同意的完整区域。映射、文件有效长度和所有权须在整次 run 期间保持稳定。ID、基址或长度不符时整段跳过。回调丢失或拒绝时不对该范围发出提示。映射是否依然有效由所有者保证，库无法独自识别被外部重映射到同一地址的新对象。不能保证时请返回 false。
4. 单个区域失效、解除映射、文件截断或重映射前，用 `yudi_launch_forget` 撤销并从应用有效表移除，后续对象必须换新 ID。进入后台、内存告急或准备重建映射时，调用 `yudi_launch_cancel`，等待工作完成，再变更映射、销毁会话。后台返回后须重新登记。fork 后子进程不能用继承的会话提交。不要持久化地址。
5. 除 cancel 外，各次调用必须串行。回调只查询应用自己的有效表，不重新进入库、释放会话或修改统计。cancel 可由另一线程发出，在下个检查点停止，不会撤销已提交的请求。等待所有调用者退出才可使用 `yudi_launch_destroy`。

## 一个调用方片段

下面假设应用在同一前台事件中，用自己的生命周期锁保护一段既有映射。实际接入时应由应用持有 session 供取消，序列化事件和销毁操作。这里的 current 是来自应用资源表的实时状态。

```c
#include "launch_hints.h"

static bool current_region(void *owner, uint64_t id, struct yudi_region *out)
{
    const struct yudi_region *current = owner;
    if (!current || current->id != id)
        return false;
    *out = *current;
    return true;
}

int request(struct yudi_launch *session, struct yudi_region *current,
            struct yudi_launch_stats *stats)
{
    return yudi_launch_run(session, current_region, current, stats);
}
```

应用可用 `yudi_launch_create(256 * 1024)` 创建会话。在每次识别出热区访问时调用 `yudi_launch_record(session, *current)` 并检查结果。随后在需要预读的节点调用上例 request。一个会话只允许一次有效 run，重复执行、跨进程、重叠和登记已满分别返回负的 EALREADY、EXDEV、EEXIST 和 ENOSPC。错误时应用继续使用正常缺页路径。没有后台触发源，接入前不会产生任何提示。

## 选择、预算和观察

按登记命中数降序，同分先登记先处理。最后一段只取剩余预算允许的整页前缀。单次最多 64 KiB。预算在系统调用前扣减，失败就停止，不重试。取消返回负的 ECANCELED。统计部件保留本次调用已经发生的进度。

- `attempted_bytes` 统计提交给内核的请求字节，包括报错的那一块。
- `accepted_bytes` 只统计返回成功的块。内核可忽略提示、扩大文件预读或部分处理后返回错误，两个计数都无法代表实际 I/O 或完成量。
- `stale_ranges` 统计被查询过且已失效的范围。预算用完后未查询的范围不计。

先验证应用生命周期和真实命中。比较相同应用启动场景的不开启与小预算两组，记录匿名换入、文件读入、短期访问、后续换出、PSI、首帧和能耗。若与文件页回收反复抵消，先停用。上述预算是原型约束，需按可观察效果决定是否接入。

## 离线用例

[test_launch_hints.c](test_launch_hints.c) 通过 GNU ld 或 LLD 的 wrap 功能替换 madvise 与 getpid。用例覆盖范围边界、重叠、重复命中、失效、代际变动、跨进程、预算、取消和报错。未来在 Linux 主机统一编译时，可在本目录使用以下命令，输出目录由调用方指定。

```sh
cc -std=c11 -Wall -Wextra -Werror launch_hints.c test_launch_hints.c \
    -Wl,--wrap=madvise -Wl,--wrap=getpid -o "${OUT_DIR:?}/test-launch-hints"
"$OUT_DIR/test-launch-hints"
```

只在测试目标链接测试文件。接入真实应用前，另需 Android 构建和生命周期验收。
