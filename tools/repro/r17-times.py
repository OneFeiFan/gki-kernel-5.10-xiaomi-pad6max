#!/usr/bin/env python3
"""Apply only the recorded r17 member times to the freshly staged headers."""
import os
from pathlib import Path
import sys


def main():
    stage = Path(sys.argv[1]).resolve(strict=True)
    expected = Path(os.environ["OUT_DIR"]) / "kernel/kheaders_data.tar.xz.tmp"
    if stage != expected or not stage.is_dir():
        raise SystemExit(f"Unexpected header staging directory: {stage}")

    entries = {".": stage}
    for root, dirs, files in os.walk(stage, followlinks=False):
        for name in dirs + files:
            entry = Path(root) / name
            entries["./" + str(entry.relative_to(stage))] = entry

    table = Path(__file__).with_name("r17-kheaders.tsv")
    rows = [line.split("\t") for line in table.read_text().splitlines()]
    if len(rows) != 9578 or [name for _, name in rows] != sorted(entries):
        raise SystemExit("r17 header list changed. Refusing to replay timestamps.")
    for epoch, name in rows:
        stamp = int(epoch)
        os.utime(entries[name], (stamp, stamp), follow_symlinks=False)
    print(f"Restored {len(rows)} r17 header timestamps", file=sys.stderr)


if __name__ == "__main__":
    main()
