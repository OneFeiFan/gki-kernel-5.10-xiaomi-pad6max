# yudi 原生 macOS 宿主内核

本分支为小米平板 6 Max 14 的 OrangeFox 和 YudiGpu 提供 Linux 5.10.272 FKI。[默认构建](docs/building.md)从 [source](source/) 导出已合入四项内存分配改动的源码，沿用原构建时间和工具链。下表记录普通启动包的配套。16 GiB 机型上已验证的 12,608 MiB 独占池另用[橙狐独占构建](docs/building.md#橙狐独占构建)。

| 核对项 | 值 |
| --- | --- |
| 内核源码树 | `509b5da331751eb8011e78de4034c5aadc310d9b` |
| Image SHA-256 | `89829edda3db334ec2743d43a00a47129a832955cbc117dc5ae0b2606801f145` |
| 实测 boot.img SHA-256 | `691f9d1764982f967a3b10fdd22fb6bee003abcd0029d0c3cdd7d996227b74a2` |

按[构建说明](docs/building.md)导出独立的 ACK 目录。内核只负责宿主接口。YudiGpu、显示桥、XNU 模块和访客内核集合由 macOS 主仓配套。OrangeFox 设备树记录集成仓库的精确提交。核对组合时从其 `macos/README.md` 开始。板级引导参数与 ramdisk 也影响 boot 摘要，本分支不分发镜像。

[源码来源](patches/README.md) · [模块验证](docs/verification.md) · [历史变更](CHANGELOG.md)

## 致谢

本内核汇集了以下项目的工作，具体到每个补丁的出处写在补丁说明里。

- [Android 通用内核](https://android.googlesource.com/kernel/common/)：android12-5.10 基线；android14-5.15 的 RCU 惰性回调回移。
- [Linux 内核](https://www.kernel.org/)：大量上游修正与功能回移。
- [小米开源内核](https://github.com/MiCode/Xiaomi_Kernel_OpenSource)：ExtM 与内存冻结。
- [KernelSU](https://github.com/tiann/KernelSU)。
- [SukiSU 补丁集](https://github.com/ShirkNeko/SukiSU_patch)：LZ4K/LZ4KD 与 zram 集成。
- [kernel-workshop-docker](https://github.com/superturtlee/kernel-workshop-docker)：容器相关补丁、LZ4 1.10 与 ARM64 汇编。
- [WildKernels](https://github.com/WildKernels/kernel_patches)：BBRv3 与 NTSync 的 5.10 回移。
- [Droidspaces](https://github.com/Goldzxcbug/Droidspaces_Kernel_patch)：SysV IPC 与 CFS 带宽的 KMI 兼容实现。
- [le9uo](https://github.com/Star-ZER0/le9uo_android12-5.10)（Star-ZER0）：工作集保护。
- [ADIOS](https://github.com/firelzrd/adios)（firelzrd）：IO 调度器。
- [linux-tkg](https://github.com/Frogging-Family/linux-tkg)：futex_waitv 回移。
- ztc1997 的 [android12-5.10 内核](https://github.com/ztc1997/android_gki_kernel_5.10_common)：zstd 1.5.7、Kcompressd，以及 TEO、f2fs 等大量回移的整理。
- Pzqqt 的 [Melt 内核](https://github.com/Pzqqt/android_kernel_xiaomi_marble)：Kcompressd 的 KMI 修正、ADIOS 修正、kmem_cache 池、长按电源键同步的移植。
- Sultan Alsawaf：减少小块分配等一系列小优化。
- [ESK](https://github.com/ESK-Project/android12-5.10-gki)：kmem_cache 池、zram 缓冲区、挂起时的 cpuidle 改动。
- [Templar](https://github.com/Steambot12/Templar-Kernel-GKI-5.10)（Steambot12）：binder 位图查找的回移、le9uo 的 OOM 兜底。
- Panchajanya1999 的 [Pixel 5.10 内核](https://github.com/Panchajanya1999/kernel-5.10)：RCU 惰性回调的 5.10 回移。
- Juhyung Park（arter97）：长按电源键同步文件系统。

## 许可

GPL-2.0，与 Linux 内核相同。
