# r17 和 FKI pre.2 的复现记录

2026-12-26 在 WSL 的 Ubuntu 22.04.5、Android Clang r416183b 和仓库锁定的 ACK 输入下验证。操作步骤见[构建说明](../building.md)，摘要检查见[验证说明](../verification.md)。

## r17 的最后 20 字节

从 `3ab5ff9b73489062ddcd7dc284e972aa6510c2b1` 干净导出的 `source/` 树为 `2eaa32fda05643fb9672a89502f46d6b48567141`。构建进程没有挂载历史镜像、原编译目录或历史 ELF。开启严格 KMI 检查，最终 Image 共 41,476,164 字节，和[发布摘要](../../tools/repro/android-r17.sha256)一致。退出构建后再与发布内核逐字节比较，差异为零。

早期诊断只在生成 kallsyms 的输入中对齐了 ThinLTO 的符号后缀，并重建了默认 initramfs 和 32 位 vDSO。此时 Image 与发布件的差异集中在偏移 `0x2295ab0` 起的 20 字节。根据 ELF 的 `.notes` 和 `.head.text` 地址定位，这一段属于主内核的 GNU Build ID。

| 产物 | 主内核 Build ID |
| --- | --- |
| 早期诊断 | `7ced0f78f770895567d41d5982b03adeb0ec750b` |
| 固定路径后从头构建 | `d3b3d868bf3a7eda5518fa2ff8e248f72e8616b9` |
| r17 发布内核 | `d3b3d868bf3a7eda5518fa2ff8e248f72e8616b9` |

### 为什么 Image 里只看到这一处

[内核 Makefile](../../source/Makefile) 在链接 vmlinux 时传入 `--build-id=sha1`。这个标识在导出 Image 之前生成。两次本地构建的完整 ELF 有五个内容不同的区段，带 `SHF_ALLOC` 标志的仅有 `.notes`。另外四个是 `.debug_info`、`.debug_line`、`.symtab`、`.strtab`。只对齐内核内嵌的符号表，仍会留下这些链接输入差异。

- 旧诊断的 `.debug_line` 有 155 处 `/ack/prebuilts-master/…`。按原路径构建后，记录为 `extracted/prebuilts-master/…` 下的 `stdarg.h` 和 `stdint.h`，各有 149 和 6 处。
- 两份 ELF 字符串表各有 550 个不同的 LLVM 数字后缀，其中各有 545 个值只出现在一份中。例如 `do_oops_enter_exit.llvm.` 后的数字由 `13511486809874923616` 变为 `12135273294616767284`。恢复源码和工具链路径后，编译器自行生成了与发布内核对应的符号名。

复现同时固定了输出目录和[历史时间记录](../building.md#r17-的时间记录)。没有写入现成的 Build ID、替换链接结果或读取旧符号后缀。原始 r17 的完整调试 ELF 未取得，逐字节相同的结论仅针对发布的 Image。单靠源码和一个时间戳也无法推回历史打包时各条目的实际时间。

## FKI pre.2

`82bdfaa2874b02ff07b61e857a7db7f73cc58c2d` 使用独立的三条虚拟路径，固定时间 `1796832828`。仅还原源码和输出路径时仍有 66 个符号名带有不同的数字后缀。将 Clang 头文件路径一并还原后，完整编译的 Image、vmlinux 均与[发布记录](../../tools/repro/fki-pre2.sha256)相符。新入口另行核对了实际路径、时间、源码树、编译器和 ACK 脚本，沿用此前同条件的全量编译结果。

以上验证只覆盖内核构建。相同的内核可以搭配不同的 boot 头、ramdisk 和设备参数。
