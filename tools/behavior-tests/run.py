#!/usr/bin/env python3
"""Host-side control-flow tests against the sources and configs of two --fixes builds."""
import argparse
from functools import lru_cache
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]
ACK = Path(os.environ.get("ACK_ROOT", REPO.parent / "kernel-sources/ack-5.10"))
CC = ACK / "prebuilts-master/clang/host/linux-x86/clang-r416183b/bin/clang"
CASES = ["cfs", "reclaim", "async-reclaim", "async-slab", "iorap", "binder", "kcompressd", "zram", "zram-bio", "bbr3", "adios", "keys", "kallsyms", "uid", "hostcall"]
FLAGS = ["-std=gnu11", "-O2", "-ftrivial-auto-var-init=zero",
         "-enable-trivial-auto-var-init-zero-knowing-it-will-be-removed-from-clang",
         "-Werror=implicit-function-declaration", "-Werror=incompatible-pointer-types"]


def require(condition, message):
    if not condition:
        raise SystemExit(message)


def section(text, start, end):
    pos = text.index(start)
    return text[pos:text.index(end, pos + len(start))] + "\n"


def function(text, start):
    pos = text.index(start)
    stop = text.index("\n}\n", pos)
    require(";" not in text[pos:text.index("{", pos)], f"Prototype matched for {start}")
    return text[pos:stop+3]


def async_reclaim_code(source):
    s = source("mm/vmscan.c")
    h = source("mm/internal.h")
    r = source("mm/rmap.c")
    code = section(h, "#define YUDI_LOOK_RADIUS", "#if defined(CONFIG_ARM64_4K_PAGES)")
    code += function(r, "static void yudi_look_fill(")
    code += section(s, "#define YUDI_PROTECT_INTERVAL", "static int __maybe_unused yudi_policy_show(")
    code += section(s, "static bool async_dedicated;", "/* Check if a page is dirty")
    code += section(s, "struct file_reclaim_sched {", "static int __maybe_unused file_reclaim_show(")
    return code


def run(args):
    trees = json.loads((REPO / "patches/fixes/series.json").read_text())["trees"]
    configs = []
    for profile, path in [("android", args.android), ("fki", args.fki)]:
        require((path / "src/source-tree").read_text().strip() == trees[profile],
                f"Expected --fixes {profile} sources")
        configs.append((path / "out/common/.config").read_text().splitlines())
    require("CONFIG_FKI=y" in configs[1] and "CONFIG_FKI=y" not in configs[0], "FKI mismatch")
    for config in configs:
        for line in ("CONFIG_INIT_STACK_ALL_ZERO=y", "CONFIG_ARM64_4K_PAGES=y",
                     "# CONFIG_NUMA is not set", "# CONFIG_INPUT_PWRKEY_SYNC_PANIC is not set"):
            require(line in config, f"Review test assumption: {line}")

    def defines(names):
        result = ""
        for name in names.split():
            key = "CONFIG_" + name
            line = next(x for x in configs[0] if x.startswith(key + "="))
            value = line.split("=", 1)[1]
            require(line in configs[1] and (value == "y" or value.isdigit()), line)
            result += f"#define {key} {1 if value == 'y' else value}\n"
        return result

    @lru_cache(None)
    def source(path):
        data = (args.fki / "src/common" / path).read_bytes()
        if not path.startswith("drivers/fki/"):
            require(data == (args.android / "src/common" / path).read_bytes(),
                    f"Common source differs for {path}")
            require(data == (REPO / "source" / path).read_bytes(), f"Local drift: {path}")
        print(hashlib.sha256(data).hexdigest(), path, flush=True)
        return data.decode()

    print(subprocess.check_output([CC, "--version"], text=True).splitlines()[0], flush=True)
    for name in args.cases or CASES:
        require(name in CASES, f"Unknown case {name}")
        unit = (HERE / (name + ".c")).read_text()
        if name == "zram":
            s = source("drivers/block/zram/zram_drv.c")
            h = source("drivers/block/zram/zram_drv.h")
            unit = defines("MI_MEMORY_FREEZE ZRAM_WRITEBACK MIUI_ZRAM_MEMORY_TRACKING") + unit
            unit = unit.replace("/* HEADER */", section(h, "#define ZRAM_FLAG_SHIFT", "struct zram_stats {"))
            code = function(s, "static inline bool init_done(")
            code += section(s, "static unsigned long zram_get_handle(", "#if PAGE_SIZE != 4096")
            code += function(s, "static ssize_t idle_store(")
            code += section(s, "static unsigned long alloc_block_bdev(", "static void zram_page_end_io(")
            code += section(s, "#define TIME_DIFF_MS", "/* default_time_list")
            code += function(s, "static void average_size(")
            code += function(s, "static void zram_free_page(struct zram *zram, size_t index)\n{")
            code += section(s, "#define PAGE_WB_SIG", "struct zram_work {")
        elif name == "kallsyms":
            unit = defines("KALLSYMS CFI_CLANG LTO_CLANG_THIN") + unit
            s = source("kernel/kallsyms.c")
            code = section(s, "#if defined(CONFIG_CFI_CLANG) && defined(CONFIG_LTO_CLANG_THIN)\n/*\n * LLVM",
                           "/*\n * Iterate over all symbols in vmlinux")
        elif name == "keys":
            unit = defines("INPUT_PWRKEY_SYNC INPUT_PWRKEY_SYNC_DELAY") + unit
            codes = source("include/uapi/linux/input-event-codes.h")
            code = "".join(re.search(r"^#define " + key + r"\s+.*$", codes, re.M)[0] + "\n"
                           for key in ["EV_KEY", "KEY_VOLUMEUP", "KEY_POWER"])
            s = source("drivers/input/misc/pwrkey-sync.c")
            code += section(s, "struct pwrkey_sync_handle {", "\n};") + "};\n"
            code += function(s, "static void pwrkey_sync_input_event(")
        elif name == "adios":
            s = source("block/adios.c")
            require(re.search(r"\.requeue_request\s*=\s*adios_requeue_request,", s), "Missing callback")
            unit = defines("MQ_IOSCHED_ADIOS") + unit
            types = section(s, "enum adios_optype {", "\n};") + "};\n"
            types += section(s, "struct adios_pcpu_completion {", "\n};\n\nunion") + "};\n"
            types += section(s, "union adios_in_flight_rqs {", "\n};") + "};\n"
            unit = unit.replace("/* TYPES */", types)
            code = "".join(function(s, start) for start in [
                "static inline struct adios_rq_data *get_rq_data(",
                "static void adios_prepare_request(", "static bool add_to_dl_tree(",
                "static void adios_request_merged(", "static void insert_to_prio_queue(",
                "static bool merge_or_insert_to_dl_tree(", "static void insert_request_post_stability(",
                "static void insert_request_pre_stability(",
                "static u64 adios_unaccount(", "static void adios_requeue_request(",
                "static void adios_completed_request("])
            code += function(source("block/blk-mq-sched.h"), "static inline void blk_mq_sched_requeue_request(")
        elif name == "cfs":
            unit = defines("FAIR_GROUP_SCHED CFS_BANDWIDTH") + unit
            code = function(source("kernel/sched/fair.c"), "static void destroy_cfs_bandwidth(")
            code += function(source("kernel/sched/core.c"), "static void cpu_cgroup_css_free(")
        elif name == "bbr3":
            unit = defines("TCP_CONG_BBR3") + unit
            s = source("net/ipv4/tcp_bbr3.c")
            code = section(s, "static void bbr3_init(", "\tbbr->skb_marked_lost") + "}\n"
        elif name == "reclaim":
            unit = defines("ANON_MIN_RATIO CLEAN_MIN_RATIO CLEAN_LOW_RATIO") + unit
            s = source("mm/vmscan.c")
            code = section(s, "unsigned int sysctl_workingset_protection ", "\n\n")
            code += section(s, "static void prepare_workingset_protection(", "\n}\n\nenum scan_balance") + "}\n"
            code += section(s, "enum scan_balance {", "\n};") + "};\n"
            code += function(s, "static void get_scan_count(")
            scan = function(s, "static void shrink_lruvec(")
            code += section(scan, "static void shrink_lruvec(", "/* Record the original scan target")
            code += "observe_scan(sc, nr);\n" + scan[scan.index("sc->anon_below_min = anon_min;"):]
            code += function(s, "static void shrink_node_memcgs(")
        elif name == "binder":
            s = source("drivers/android/binder.c")
            code = section(s, "static bool is_rt_policy(", "static void binder_do_set_priority(")
            code += section(s, "struct yudi_binder_txn {", "static void binder_transaction_priority(")
            code += function(s, "static void binder_transaction_priority(")
        elif name == "async-reclaim":
            unit = defines("MMU ARM64_4K_PAGES SYSFS") + unit
            code = async_reclaim_code(source)
        elif name == "async-slab":
            s = source("mm/vmscan.c")
            code = section(s, "struct yudi_slab_work {", "static int __maybe_unused yudi_slab_show(")
        elif name == "iorap":
            unit = defines("ANDROID_VENDOR_HOOKS ARM64_4K_PAGES") + unit
            s = source("mm/yudi_iorap.c")
            code = section(s, "struct launch_key {", "static void launch_fault(")
            code += section(s, "static void launch_control(", "static int launch_open(")
            code += function(s, "static long launch_ioctl(")
        elif name == "zram-bio":
            unit = defines("SWAP ZRAM ZRAM_WRITEBACK BLK_CGROUP") + unit
            s = source("mm/page_io.c")
            code = function(source("drivers/block/zram/zram_drv.c"), "bool zram_is_wb_disk(")
            code += section(s, "static unsigned int zram_bio __read_mostly;", "static int zram_bio_set(")
            code += "".join(function(s, start) for start in [
                "static int zram_bio_set(", "static int zram_bio_stats_get(",
                "static int zram_bio_stats_set(", "static bool zram_bio_kswapd(",
                "static void observe_zram_bio("])
        elif name == "kcompressd":
            s = source("mm/page_io.c")
            code = function(s, "static bool swap_sched_async_compress(")
            code += function(s, "int kcompressd(void *p)\n{")
        elif name == "uid":
            unit = defines("UID_SYS_STATS TASK_XACCT TASK_IO_ACCOUNTING RT_MUTEXES") + unit
            s = source("drivers/misc/uid_sys_stats.c")
            types = section(s, "struct io_stats {", "static void init_hash_table_and_lock(")
            types += section(s, "struct uid_sample {", "\n};") + "};\n"
            unit = unit.replace("/* TYPES */", types)
            code = "".join(function(s, start) for start in [
                "static u64 compute_write_bytes(", "static void compute_io_bucket_stats(",
                "static void add_task_io(", "static uid_t stats_uid(",
                "static int compare_uid(", "static int discover_live_uids(",
                "static void sample_live_tasks(", "static void update_io_stats_uid(",
                "static int process_notifier("])
        elif name == "hostcall":
            s = source("drivers/fki/fki_hostcall.c")
            unit = unit.replace("/* STATE */", section(s, "static void *hc_buf;", "struct hc_call {")
                                + function(s, "static void hc_cancel_locked("))
            code = section(s, "static ssize_t hc_read(", "static long hc_xlate_one(")
            code += function(s, "static int hc_dev_release(")
        with TemporaryDirectory(prefix="yudi-branch-") as tmp:
            exe = Path(tmp) / name
            subprocess.run([CC, *FLAGS, "-x", "c", "-", "-o", exe], cwd=tmp, text=True,
                           input=unit.replace("/* FUNCTIONS */", code), check=True)
            subprocess.run([exe], cwd=tmp, check=True, timeout=5)
        print(f"PASS {name}", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("android", type=Path)
    parser.add_argument("fki", type=Path)
    parser.add_argument("cases", nargs="*", help=", ".join(CASES))
    run(parser.parse_args())
