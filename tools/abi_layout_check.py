#!/usr/bin/env python3
"""Check key struct offsets/sizes against the stock 5.10.272 GKI layout.

Expected values are from the AOSP GKI 5.10.272 baseline (out-final).
cfs_rq keeps the stock vendor data array at 344; the CFS bandwidth
pointer lives in the tail padding at 472, so there is no layout
exception. ipc_ids and netns_ipv4 must also keep the stock layout.
"""
import argparse
import re
import subprocess
import sys

EXPECTED = {
    "css_set": {"size": 408, "fields": {"cgrp_links": 312}},
    "cgroup": {"size": 2752, "fields": {"cset_links": 504}},
    "ipc_ids": {"size": 272, "fields": {"key_ht": 104}},
    "netns_ipv4": {"size": 960, "fields": {"tcp_death_row": 640}},
    "cfs_rq": {
        "size": 512,
        "fields": {"cfs_bandwidth": 472, "android_vendor_data1": 344},
    },
    "task_group": {"size": 448, "fields": {}},
}


def struct_sizes(vmlinux):
    out = subprocess.run(["pahole", "-s", vmlinux],
                         capture_output=True, text=True, check=True).stdout
    sizes = {}
    for line in out.splitlines():
        parts = line.split()
        if len(parts) < 2 or parts[0] not in EXPECTED:
            continue
        try:
            sizes.setdefault(parts[0], int(parts[1]))
        except ValueError:
            pass
    return sizes


def struct_fields(vmlinux, name):
    out = subprocess.run(["pahole", "-C", name, vmlinux],
                         capture_output=True, text=True, check=True).stdout
    fields = {}
    for line in out.splitlines():
        match = re.search(
            r"\b([A-Za-z_]\w*)(?:\[[^\]]*\])?;\s*/\*\s*(\d+)\s+(\d+)\s*\*/",
            line)
        if match:
            fields.setdefault(match.group(1), int(match.group(2)))
    return fields


def gdb_layout(vmlinux, expected=EXPECTED):
    # One DWARF lookup per required struct, without enumerating every kernel type.
    cmd = ["gdb", "-nx", "-q", "-batch", "-iex", "set auto-load off",
           "-iex", "set debuginfod enabled off", "-ex", "set language c"]
    keys = []
    for name, spec in expected.items():
        for field in [None, *spec["fields"]]:
            expr = f"sizeof(struct {name})" if field is None else (
                f"(unsigned long)&((struct {name} *)0)->{field}")
            keys.append((name, field))
            cmd += ["-ex", 'printf "LAYOUT %lu\\n", ' + expr]
    proc = subprocess.run([*cmd, "--", vmlinux], stdout=subprocess.PIPE,
                          text=True, check=True)
    values = re.findall(r"^LAYOUT ([0-9]+)$", proc.stdout, re.M)
    if len(values) != len(keys):
        raise SystemExit("Incomplete GDB result")
    return {key: int(value) for key, value in zip(keys, values)}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("vmlinux", nargs="?", default="out/dist/vmlinux")
    parser.add_argument("--gdb", action="store_true", help="read DWARF directly with GDB")
    parser.add_argument("--stock-cfs", action="store_true",
                        help="check the stock layout without the optional CFS bandwidth pointer")
    args = parser.parse_args()
    expected_layout = EXPECTED.copy()
    if args.stock_cfs:
        expected_layout["cfs_rq"] = {"size": 512, "fields": {"android_vendor_data1": 344}}
    vmlinux = args.vmlinux
    layout = gdb_layout(vmlinux, expected_layout) if args.gdb else None
    sizes = struct_sizes(vmlinux) if layout is None else {}
    failures = []
    for name, expected in expected_layout.items():
        size = layout[name, None] if layout is not None else sizes.get(name)
        if size != expected["size"]:
            failures.append("%s: size %s != %d" %
                            (name, size, expected["size"]))
        fields = struct_fields(vmlinux, name) if layout is None else {}
        for field, offset in expected["fields"].items():
            got = layout[name, field] if layout is not None else fields.get(field)
            if got != offset:
                failures.append("%s.%s: offset %s != %d" %
                                (name, field, got, offset))
    if failures:
        print("LAYOUT FAIL: " + vmlinux)
        for item in failures:
            print("  " + item)
        return 1
    print("LAYOUT OK: " + vmlinux)
    if not args.stock_cfs:
        print("  cfs_rq matches stock, CFS pointer at 472 in the tail padding")
    return 0


if __name__ == "__main__":
    sys.exit(main())
