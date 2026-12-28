#!/usr/bin/env python3
"""Compare two read-only Yudi counter snapshots. Never infer a hit from a switch."""
import argparse
from math import isfinite
from pathlib import Path
import re

BLOCK_STATS = {
    "io_stat": ("failed_reads", "failed_writes", "invalid_io", "notify_free"),
    "mm_stat": ("original_B", "compressed_B", "mem_used_B", "limit_B", "peak_B",
                "same_pages", "compacted", "huge_pages", "lowratio_pages"),
    "bd_stat": ("bd_used_4K", "bd_reads_4K", "bd_writes_4K",
                "frozen_used_4K", "frozen_reads_4K", "frozen_writes_4K"),
}
BLOCK_COUNTERS = {"failed_reads", "failed_writes", "invalid_io", "notify_free",
                  "bd_reads_4K", "bd_writes_4K", "frozen_reads_4K", "frozen_writes_4K"}
VM = {"pswpin", "pswpout", "pgmajfault", "workingset_refault_file",
      "pgscan_kswapd", "pgsteal_kswapd"}
CONFIG_FIELDS = {"vendor_hooks", "enabled", "provider_allowed", "interval_ms", "radius",
                 "online", "mode", "thread_ready", "dedicated", "avoid_high", "fifo",
                 "look_enabled", "look_vendor", "mapped_enabled", "mapped_vendor", "limit"}
GAUGES = CONFIG_FIELDS | {"pending", "peak", "busy"}


def load(path):
    state, counters = {}, {}

    def put(key, value, counter=False):
        if key in state or key in counters:
            raise ValueError(f"{path}: duplicate {key}")
        if value == "?":
            state[key] = "?"
        elif counter:
            if not value.isdecimal():
                raise ValueError(f"{path}: invalid counter {key}")
            counters[key] = int(value)
        else:
            state[key] = value

    for line in path.read_text(encoding="utf-8").splitlines():
        parts = line.split()
        if not parts:
            continue
        if len(parts) < 2:
            raise ValueError(f"{path}: incomplete line")
        if parts[1] == "?":
            put(parts[0], "?")
            continue
        key, vals = parts[0], parts[1:]
        if key in {"format", "boot", "kernel", "start", "end"}:
            put(key, vals[0])
        elif key in VM:
            put(key, vals[0], True)
        elif key == "pressure":
            for field in vals[1:]:
                if field.startswith("total="):
                    put("psi." + vals[0] + "_us", field[6:], True)
        elif key in ("look", "reclaim", "yudi_sched", "bio", "policy", "slab", "iorap"):
            if key == "yudi_sched" and vals[0].isdigit():
                vals.insert(0, "enabled")
            if vals[0] == "node" and len(vals) >= 2:
                key += "." + vals[1]
                vals = vals[2:]
            if len(vals) % 2:
                raise ValueError(f"{path}: invalid fields for {key}")
            for name, value in zip(vals[::2], vals[1::2]):
                put(key + "." + name, value, name not in GAUGES)
        elif re.fullmatch(r"zram[0-9]+\.[a-z_]+", key):
            disk, attr = key.split(".")
            if attr in BLOCK_STATS:
                if len(vals) not in ({3, 6} if attr == "bd_stat" else {len(BLOCK_STATS[attr])}):
                    raise ValueError(f"{path}: unknown field count for {key}")
                for name, value in zip(BLOCK_STATS[attr], vals):
                    put(disk + "." + name, value, name in BLOCK_COUNTERS)
            else:
                put(key, " ".join(vals))
    if state.get("format") != "1" or any(state.get(field, "?") == "?" for field in ("boot", "kernel", "start", "end")):
        raise ValueError(f"{path}: incomplete snapshot or unknown version")
    start, end = float(state["start"]), float(state["end"])
    if not (isfinite(start) and isfinite(end) and 0 <= start <= end):
        raise ValueError(f"{path}: invalid uptime")
    return state, counters


def compare(first, second):
    a, ca = load(first)
    b, cb = load(second)
    if a["boot"] != b["boot"] or a["kernel"] != b["kernel"]:
        raise ValueError("snapshots are from different boots or kernels")
    if float(b["start"]) <= float(a["end"]):
        raise ValueError("captures overlap or are out of order")
    for key in set(a) | set(b):
        if key.rsplit(".", 1)[-1] in CONFIG_FIELDS | {
                "disksize", "active", "backing", "comp_algorithm", "writeback_limit_enable"}:
            if a.get(key) != b.get(key):
                raise ValueError(f"configuration changed during the observation: {key}")
    if not ca.keys() & cb.keys():
        raise ValueError("no comparable counters")
    rows = []
    for name in sorted((a.keys() | b.keys() | ca.keys() | cb.keys()) - {"format", "boot"}):
        delta = "-"
        if name in ca and name in cb:
            if cb[name] < ca[name]:
                raise ValueError(f"counter decreased, check for a reset: {name}")
            delta = cb[name] - ca[name]
        rows.append((name, a.get(name, ca.get(name, "?")), b.get(name, cb.get(name, "?")), delta))
    return rows


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("before", type=Path)
    parser.add_argument("after", type=Path)
    args = parser.parse_args()
    try:
        results = compare(args.before, args.after)
    except (OSError, ValueError) as error:
        parser.error(str(error))
    print("field", "before", "after", "delta", sep="\t")
    for row in results:
        print(*row, sep="\t")
