# 构建

## 准备源码

`source/` 是在 ACK `android12-5.10-lts` 的 `8059ae2`（2026-10-24，Linux 5.10.272）上应用全部补丁后的内核树，对应 Android 构建环境里的 `common/` 目录。构建还需要 AOSP 的 `build/` 和 `prebuilts/`，它们不在本仓库里。

### 普通安卓与 FKI

`pad6max` 的 `source/` 跟踪普通 Android 修复版。FKI pre.2 的源码和宿主补丁来自[清单](../patches/series.json)固定的 `82bdfaa28` 提交，该提交保留在 `codex/yudi-fki-rec` 的历史中。开发版修复在默认分支的 [fixes](../patches/fixes/README.md) 维护。用默认分支的工具即可构建两个修复版与两个发布版，无需切换分支或手工追加宿主补丁。

### 获取固定版本的工具

使用 x86_64 Linux 或 WSL 的 Linux 文件系统。已验证的环境是 Ubuntu 22.04，使用 Bash、sh、Git、Perl、rsync、Python 3、GNU tar、gzip、bubblewrap（`bwrap`，需允许创建用户命名空间）和常用的 Linux 编译工具。在线获取工具还需要 curl。打包示例会用到 unzip。下面的克隆保留两个远程分支。已在仓库中的用户从设置 `ACK_ROOT` 开始。

~~~bash
git clone --branch pad6max https://github.com/OneFeiFan/gki-kernel-5.10-xiaomi-pad6max.git gki-yudi
cd gki-yudi
export ACK_ROOT="$(realpath -m ../kernel-sources/ack-5.10)"
python3 -B tools/ack.py fetch "$ACK_ROOT" --cache "$HOME/.cache/yudi-ack"
~~~

[依赖清单](../tools/ack-lock.json) 固定 Android 12 / Linux 5.10 使用的七项 AOSP 输入，包括内核构建脚本、Clang r416183b、GAS、宿主 GCC 工具、两组构建工具和 mkbootimg。`fetch` 从 Android 官方仓库获取指定提交，按 Git 树校验内容、符号链接和可执行位，再放入目标路径。若大文件下载中断，重试会沿用已校验的目录。已有目录不匹配时请使用新目录。只检查时执行 `python3 -B tools/ack.py check "$ACK_ROOT"`。两个兼容树仅容许旧导出缺少已知的 `.gitignore`。

离线恢复时，准备好上一步完整的七个缓存包，把在线 `fetch` 换成以下命令。缓存文件名是对应树 ID 加 `.tar.gz`。工具目录和缓存均放在仓库外。

~~~bash
python3 -B tools/ack.py fetch "$ACK_ROOT" --offline --cache "$HOME/.cache/yudi-ack"
~~~

## 构建修复版

使用完整 Git 历史和上面准备好的工具，另安装 GDB。选择新的仓库外目录。以下两个命令分别编译一次，第三条运行[主机回归](verification.md#检查修复版的运行分支)。

~~~bash
work=$(mktemp -d)
tools/build-kernel.sh --fixes android "$work/fixed-android"
tools/build-kernel.sh --fixes fki "$work/fixed-fki"
python3 -B tools/behavior-tests/run.py "$work/fixed-android" "$work/fixed-fki"
~~~

`--fixes` 包含完整补丁导入，不接受部分选择、自选提交或 `android-r17`。工具先恢复相应发布树，再应用并校验[修复清单](../patches/fixes/series.json)。普通版还核对当前 `source/`。两版使用各自固定路径和同一构建时间 `1798304400`，沿用配置、符号表与布局检查。`build.inputs` 中 `commit` 表示发布基线，`tree` 表示实际构建树，`fixes=1` 表示带修复。`outputs.sha256` 记录新产物，旧发布摘要只用于下节中的对应版本。

## 从补丁重新构建

复现原系列时，在 `pad6max` 仓库根目录使用 `--from-patches`。其中 `android` 默认使用 r17 源码和提交时间，只有 `android-r17` 使用 r17 专用打包时间。目标目录放在 Linux 文件系统，且尚不存在。导入会先在独立索引中锁定 ACK 基线，然后按当前清单应用补丁，逐层检查通用、普通 Android 和 FKI 源码树。导出前再与所选提交的 `source/` 比较。任意一步失败即停止。下列命令各自生成独立的工作目录。

~~~bash
work=$(mktemp -d)
tools/build-kernel.sh --from-patches android "$work/android"
tools/build-kernel.sh --from-patches android-r17 "$work/r17"
tools/build-kernel.sh --from-patches fki "$work/fki"
~~~

如有独立的 ACK 内核 Git 仓库，运行 `export ACK_GIT=/path/to/common`。它与提供编译工具的 `ACK_ROOT` 分开。未提供 `ACK_GIT` 时，按[补丁说明](../patches/README.md)用历史 Git 对象还原并核对原始基线。`--check --from-patches` 只导入和检查环境。全量编译后自动检查配置、符号表和 ABI 布局，需要安装 GDB。保留 `prepare.log`、`build.inputs`、`build.log` 和 `gates.log`。发布版另外核对[镜像摘要](verification.md)。

## 直接从提交用固定路径和时间编译

在 `pad6max` 检出目录执行。按需选一条构建命令。`work` 在 Linux 文件系统上，目标子目录必须尚不存在，放在仓库和 `ACK_ROOT` 之外。每次都用新目录，避免 ThinLTO 缓存复用旧的内嵌配置。

~~~bash
work=$(mktemp -d)
tools/build-kernel.sh android "$work/android"
tools/build-kernel.sh fki "$work/fki"
tools/build-kernel.sh android-r17 "$work/r17"
~~~

| 模式 | 默认源码 | UTC 时间来源 | 构建结束时自动核对 |
| --- | --- | --- | --- |
| `android` | 本地 `pad6max` | 指定提交的提交者时间 | 输出摘要供留存 |
| `fki` | pre.2 的 `82bdfaa2874b02ff07b61e857a7db7f73cc58c2d` | pre.2 固定为 `1796832828`，其他提交取提交者时间 | pre.2 的 [Image 和 vmlinux](../tools/repro/fki-pre2.sha256) |
| `android-r17` | r17 的 `3ab5ff9b73489062ddcd7dc284e972aa6510c2b1` | 版本串固定为 `1793510026`，分开处理下面两组打包时间 | r17 的 [Image](../tools/repro/android-r17.sha256) |

`android` 和 `fki` 允许在目录后加一个 Git 提交、分支或标签。`android-r17` 固定使用发布提交。单分支或浅克隆需先取回目标提交。直接构建模式只读取提交里的 `source/`。补丁模式读取工作区清单和补丁内容，并要求结果与目标提交一致。默认使用仓库旁的 `kernel-sources/ack-5.10`，也可设置 `ACK_ROOT`。默认并行度为 12，使用 `JOBS=8` 等环境变量调整。

只检查环境时，把 `--check` 放在模式前。它会验证工具、导出源码、进入隔离目录并读取 ACK 的时间和编译器路径，不编译内核。正式编译另选新目录。

~~~bash
tools/build-kernel.sh --check fki "$work/check-fki"
~~~

[构建脚本](../tools/build-kernel.sh) 先核对七项依赖，用 [prepare-build.sh](../tools/prepare-build.sh) 导出源码，检查 `CONFIG_FKI`，创建空 `common/.scmversion`，只在 ACK 脚本的副本中接入 `SOURCE_DATE_EPOCH`。之后换到独立的断网环境，挂载新源码、空输出目录和只读工具链，启用 `KMI_SYMBOL_LIST_STRICT_MODE=1`。源码、输出和 Clang 的绝对路径分别影响调试信息、嵌入配置和 ThinLTO 符号。脚本里的历史路径仅在隔离环境生效，宿主机无需建立旧目录。导出目录内的工具链接也只供隔离构建使用。

### r17 的时间记录

历史内核没有统一所有归档时间。默认 initramfs 取 `1793510027`。内嵌的 `kheaders_data.tar.xz` 含 9,578 项，使用了 11 个不同的秒值。[清单](../tools/repro/r17-kheaders.tsv) 记录从 r17 发布件读取的各项 Unix 秒数和相对路径，以制表符分隔。仅凭 Git 提交时间推不出这些值。

`android-r17` 临时覆盖两个打包脚本。所有头文件从本次源码和构建输出生成。[时间脚本](../tools/repro/r17-times.py) 先核对完整条目列表，再设置打包临时目录中各项的时间。旧 Image、旧头文件内容、编译对象、符号后缀和 Build ID 都不作为编译输入。发布摘要只在生成产物后用于校验。日常 Android 和 FKI 构建均不读这张表。

### 查找结果

每个目标目录中的 `out/dist/Image` 是内核，`out/dist/vmlinux` 带调试信息。保留 `build.inputs`、`ack.log`、`build.log`、`src/toolchain.sha256`、`outputs.sha256`、配置与符号表。检查方法见[验证说明](verification.md)。脚本不会生成或刷写 boot 镜像。

## 打包普通 Android boot 镜像

FKI 使用专用的内存划分和启动参数，请按[宿主内核说明](https://github.com/OneFeiFan/yudi-macos-xnu/blob/main/docs/KERNEL.md) 配对固件和 ramdisk。

两个镜像使用同一个 `Image`，区别只在 ramdisk。

工具位于 `$ACK_ROOT/tools/mkbootimg`。在上一步的普通版输出目录运行下面的命令，例如 `cd "$work/android"` 或 `cd "$work/r17"`。普通版 ramdisk 取自 Google 的 GKI 认证镜像。

```sh
mkdir -p gki
curl -fLO https://dl.google.com/android/gki/gki-certified-boot-android12-5.10-2026-10_r1.zip
unzip -o gki-certified-boot-android12-5.10-2026-10_r1.zip boot-5.10.img -d gki
python3 -B "$ACK_ROOT/tools/mkbootimg/unpack_bootimg.py" --boot_img gki/boot-5.10.img --out gki/unpack
```

不带 root 的镜像：

```sh
python3 -B "$ACK_ROOT/tools/mkbootimg/mkbootimg.py" --header_version 4 \
  --kernel out/dist/Image \
  --ramdisk gki/unpack/ramdisk \
  --os_version 12.0.0 --os_patch_level 2025-09 \
  -o yudi-noroot.img
```

带 KernelSU 的镜像：先在设备上用 `ksud` 生成带 KernelSU 的 ramdisk，从输出的镜像里解出 ramdisk，再和本项目的 `Image` 组合。`ksud` 取自 KernelSU 的发布页。

```sh
# 仅在有对应工具的设备端运行，输入镜像应先放到指定位置
ksud boot-patch -b /data/local/tmp/boot-5.10.img -o /data/local/tmp
```

将设备输出的镜像复制到构建目录，命名为 `ksu-patched.img`，回到 Linux 构建目录执行以下命令。

```sh
python3 -B "$ACK_ROOT/tools/mkbootimg/unpack_bootimg.py" --boot_img ksu-patched.img --out ksu
python3 -B "$ACK_ROOT/tools/mkbootimg/mkbootimg.py" --header_version 4 \
  --kernel out/dist/Image \
  --ramdisk ksu/ramdisk \
  --os_version 12.0.0 --os_patch_level 2025-09 \
  -o yudi-ksu.img
```

这里要用 `ksud boot-patch`，不能用 `boot-patch-v2`。GKI 认证镜像的内核在 `image_size` 之后带有 BTF 等元数据，v2 会拒绝这样的输入。本项目的 `Image` 还带有 CFI 别名，v2 会报符号不唯一。

## boot 头部的版本字段

`--os_version 12.0.0 --os_patch_level 2025-09` 与原厂 `boot.img` 的头部一致。GKI 认证镜像自带的补丁级别是 `2099-12`，不要沿用。

设备上 KeyAttestation 显示的 boot 补丁级别由 TEE 维护，与这个头部字段无关。保持原厂的值，是为了避免不同引导程序或 Keymaster 实现对异常值的未知处理。
