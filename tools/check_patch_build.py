#!/usr/bin/env python3
"""Check the resolved configuration, exported symbols and layouts after a full import."""
import argparse
import hashlib
from pathlib import Path
import re
import subprocess
import sys

from patch_series import DEFCONFIG, LOCK, ROOT, plan


def declared_config(selected):
    result = {}
    for key, raw in selected.items():
        active = False
        for line in raw.decode().splitlines():
            if line.startswith("diff --git "):
                active = line == f"diff --git a/{DEFCONFIG} b/{DEFCONFIG}"
            if not active:
                continue
            enable = re.fullmatch(r"\+(CONFIG_\w+)=(.+)", line)
            disable = re.fullmatch(r"\+# (CONFIG_\w+) is not set", line)
            if enable or disable:
                symbol = (enable or disable)[1]
                if symbol in result:
                    raise SystemExit(f"{key}: conflicting declarations for {symbol}")
                result[symbol] = enable[2] if enable else "n"
    return result


def verify_config(selected, config, profile=None):
    expected = declared_config(selected)
    # r17 carries an unsatisfied SIP request. Preserve both the published source
    # and its resolved values. A change to either requires an explicit review.
    sip = "CONFIG_IP_VS_PE_SIP"
    if "0005" in selected:
        if expected.get(sip) != "y":
            raise SystemExit("Review the r17 SIP exception before changing its request")
        expected[sip] = expected["CONFIG_NF_CONNTRACK_SIP"] = "n"
        print("r17 exception: IP_VS_PE_SIP requested but disabled with NF_CONNTRACK_SIP")
    if profile:
        expected["CONFIG_FKI"] = "y" if profile == "fki" else "n"
    if "0004" in selected:
        for name in ("DEVICE", "PIDS", "PERF", "NET_CLASSID"):
            expected["CONFIG_CGROUP_" + name] = "y"
    actual = {}
    for line in config.read_text().splitlines():
        if line.startswith("CONFIG_") and "=" in line:
            name, value = line.split("=", 1)
            actual[name] = value
    if actual.get("CONFIG_ARM64") != "y":
        raise SystemExit("Expected a resolved ARM64 .config")
    if "0004" not in selected and actual.get("CONFIG_CGROUP_NET_CLASSID") in ("y", "m"):
        raise SystemExit("Active net_cls controller without patch 0004")
    failures = [f"{name}: expected {value}, got {actual.get(name, 'n')}"
                for name, value in expected.items() if actual.get(name, "n") != value]
    if failures:
        raise SystemExit("\n".join(failures))
    print(f"Resolved configuration OK ({len(expected)} checks)", flush=True)
    return actual


def verify_symbols(symbols, profile):
    data = symbols.read_bytes()
    if hashlib.sha256(data).hexdigest() != LOCK["symvers_sha256"][profile]:
        raise SystemExit(f"Export table changed: {symbols}. Inspect with tools/symvers_diff.py")
    print(f"Export table OK ({len(data.splitlines())} entries)", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("profile", choices=LOCK["trees"])
    parser.add_argument("--only", nargs="+", metavar="ID", help="same selection as patch_series.py")
    parser.add_argument("--config-only", action="store_true", help="check only the resolved .config")
    parser.add_argument("out", type=Path, help="ACK output directory containing common/ and dist/")
    args = parser.parse_args()
    config = args.out / "common/.config"
    dist = args.out / "dist"
    selected, _ = plan(args.profile, args.only)
    actual = verify_config(selected, config, args.profile)
    if not args.only:
        subprocess.run([sys.executable, "-B", ROOT / "tools/check_config.py", config], check=True)
    if args.config_only:
        return
    verify_symbols(dist / "vmlinux.symvers", "fki" if args.profile == "fki" else "android")
    flags = [] if actual.get("CONFIG_CFS_BANDWIDTH") == "y" else ["--stock-cfs"]
    subprocess.run([sys.executable, "-B", ROOT / "tools/abi_layout_check.py",
                    "--gdb", *flags, dist / "vmlinux"], check=True)


if __name__ == "__main__":
    main()
