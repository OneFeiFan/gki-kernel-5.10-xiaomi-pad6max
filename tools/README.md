# 验证与镜像工具

门禁的步骤和通过标准见 [docs/verification.md](../docs/verification.md)。

## 准备和诊断

从仓库根目录按需使用以下工具。命令与版本选择见[构建说明](../docs/building.md)。

- [patch_series.py](patch_series.py) 在独立索引中核对依赖和应用顺序，验证整树 ID，支持 `--only` 和 `--export`。见[补丁导入说明](../patches/README.md)。
- [check_patch_build.py](check_patch_build.py) 检查最终配置、符号表和 ABI 布局。`--from-patches` 与 `--fixes` 都在完整编译后自动执行。
- `python3 -B tools/test_patch_series.py -v` 运行离线检查，覆盖拆分项、依赖、配置和失败处理。
- [build-kernel.sh](build-kernel.sh) 使用固定路径和时间编译 `android`、`fki` 或 `android-r17`。`--check` 仅验证环境并导出。`repro/` 保存发布摘要和 r17 专用的时间记录及处理脚本。
- [behavior-tests/run.py](behavior-tests/run.py) 从两套 `--fixes` 构建的源文件提取运行分支，提供 13 组确定性主机检查，见[验证说明](../docs/verification.md#检查修复版的运行分支)。
- [launch-hints](launch-hints/README.md) 提供自进程热区登记、复核、取消和限额预读原型，需应用明确接入。
- [moon-state](moon-state/README.md) 采集同一启动内的只读统计，用主机 Python 对照累计值和配置变化。
- [prepare-build.sh](prepare-build.sh) 只负责导出提交和准备 ACK 脚本。单独执行时不会创建隔离环境或还原历史归档时间。
- `python3 -B tools/ack.py check "$ACK_ROOT"` 按 [ack-lock.json](ack-lock.json) 核对七项构建输入。用 `fetch` 获取缺失目录，支持 `--cache` 和 `--offline`。
- `tools/check-fki-source.sh [ANDROID_REF] [FKI_REF]` 检查普通版源码加 FKI 补丁是否与目标提交的源码完全一致。省略参数时使用 `patches/series.json` 固定的 Android r17 和 FKI pre.2 提交。
- `bash tools/bisect_configs.sh 新目录 [厂商模块目录]` 在独立的安卓源码副本中逐组编译配置并检查 CRC。每组有自己的输出目录。默认读取同级工作区的 `kernel-sources/work/images/vendor_boot/root/lib/modules`。
- `bash tools/gencrc.sh 标签 kernel/module "" 构建目录/out/common` 从可信的本地 Kbuild 命令提取预处理结果。第三个参数可指定替代源码树。可通过 `CLANG` 和 `GENCRC_DIR` 指定编译器和输出位置。
- `python3 tools/gen_config_map.py defconfig_append 构建配置 Docker检查文本 新报告.md` 读取显式提供的参考配置、`.config` 和 `docker-check-config.sh` 的文本输出，写入新报告。原参考配置需另行提供。

## KMI 与配置门禁

| 脚本 | 作用 |
| --- | --- |
| `symvers_diff.py` | 对比基线与新构建的 `vmlinux.symvers`：缺失、新增、CRC 变化 |
| `crc_scan.py` | 批量扫描目录下所有 `.ko` 的 `__versions` CRC 是否与内核 `vmlinux.symvers` 匹配 |
| `crc_check.py` | 单个模块的 `__versions` CRC 与 `vmlinux.symvers` 对比 |
| `check_config.py` | 构建出的 `.config` 是否丢了必需的选项 |
| `abi_layout_check.py` | 关键结构体的偏移和大小是否与原厂 5.10.272 GKI 一致（默认 `pahole`，也可加 `--gdb`） |
| `gencrc.sh` | 用构建目录里记录的编译命令，对单个编译单元跑 cpp + genksyms，定位 CRC 变化的来源 |
| `bisect_configs.sh` | 按配置分组逐个编译，检查厂商模块 CRC 是否被某组配置破坏 |

## 镜像

| 脚本 | 作用 |
| --- | --- |
| `bootimg_extract.py` | 按 boot header v3/v4 解析 `boot.img`，导出 kernel 和 ramdisk |
| `bootimg_repack.py` | 按 boot v4 布局重新打包 |
| `vendor_boot_extract.py` | 解析 `vendor_boot` v4，导出各 vendor ramdisk 片段 |
| `cpio_list.py` | 列出或解出 newc cpio 的条目，检查 ramdisk 内容 |
| `cpio_repack.py` | 还原被 Magisk 改过的 ramdisk cpio |

## 设备与容器

| 脚本 | 作用 |
| --- | --- |
| `collect_system_state.sh` | 在设备上收集内核、模块和系统状态 |
| `docker-check-config.sh` | Docker 官方的 check-config（改编自 lxc-checkconfig），检查容器所需的内核选项 |
| `gen_config_map.py` | 生成 Docker 所需配置的映射表：5.10 适用性、当前值、check-config 状态 |
