#!/usr/bin/env python3
"""Fetch or check the pinned external Android 12 / 5.10 kernel build inputs."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import stat
import subprocess
import tempfile

LOCK = Path(__file__).with_name("ack-lock.json")
AOSP = "https://android.googlesource.com/"


def git_id(kind, data):
    return hashlib.sha1(kind + b" %d\0" % len(data) + data).digest()


def tree_id(root):
    """Match Git's tree ordering, executable bits and symbolic links."""
    entries = []
    for path in root.iterdir():
        if path.name == ".git":
            continue
        info = path.lstat()
        name = os.fsencode(path.name)
        if path.is_symlink():
            mode = b"120000"
            ident = git_id(b"blob", os.fsencode(os.readlink(path)))
        elif path.is_dir():
            mode, ident = b"40000", tree_id(path)
        elif stat.S_ISREG(info.st_mode):
            mode = b"100755" if info.st_mode & stat.S_IXUSR else b"100644"
            digest = hashlib.sha1(b"blob %d\0" % info.st_size)
            with path.open("rb") as stream:
                for chunk in iter(lambda: stream.read(1024 * 1024), b""):
                    digest.update(chunk)
            ident = digest.digest()
        else:
            raise SystemExit(f"Unexpected file type: {path}")
        key = name + b"/" if mode == b"40000" else name
        entries.append((key, mode + b" " + name + b"\0" + ident))
    return git_id(b"tree", b"".join(value for _, value in sorted(entries)))


def check(path, item, *, original=False):
    if not path.is_dir():
        raise SystemExit(f"Missing directory: {path}")
    actual = tree_id(path).hex()
    if actual != item["tree"]:
        # Two known source archives omit only abi/.gitignore or .gitignore.
        if original or actual != item.get("tree_without_gitignore"):
            raise SystemExit(f"Toolchain mismatch: {path} {actual} != {item['tree']}")
    print(f"OK {actual} {path}", flush=True)


def fetch(dest, item, cache, offline):
    dest.parent.mkdir(parents=True, exist_ok=True)
    suffix = item.get("subdir", "")
    url = f"{AOSP}{item['repo']}/+archive/{item['commit']}"
    if suffix:
        url += "/" + suffix
    url += ".tar.gz"
    # Only accept a complete, pinned tree. Partial extractions stay out of ACK_ROOT.
    with tempfile.TemporaryDirectory(dir=dest.parent, prefix=".ack-") as tmp:
        top = Path(tmp)
        source = top / "export"
        source.mkdir()
        name = item["tree"] + ".tar.gz"
        archive = (cache or top) / name
        if not archive.exists():
            if offline:
                raise SystemExit(f"Missing offline archive: {archive}")
            print(f"Fetching {url}", flush=True)
            partial = top / "download"
            subprocess.run(["curl", "--fail", "--silent", "--show-error", "--location",
                            "--proto", "=https", "--retry", "2", "--connect-timeout",
                            "20", "--speed-limit", "1024", "--speed-time", "120",
                            "--output", partial, url], check=True)
            archive = partial
        subprocess.run(["tar", "--no-same-owner", "-xzf", archive, "-C", source], check=True)
        check(source, item, original=True)
        if cache and archive.parent == top:
            with tempfile.NamedTemporaryFile(dir=cache, delete=False) as cached:
                with archive.open("rb") as data:
                    shutil.copyfileobj(data, cached)
            os.replace(cached.name, cache / name)
        if dest.exists() or dest.is_symlink():
            raise SystemExit(f"Destination exists: {dest}")
        source.rename(dest)


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("action", choices=("check", "fetch"))
    cli.add_argument("root", type=Path)
    cli.add_argument("--cache", type=Path, help="optional local directory for AOSP archives")
    cli.add_argument("--offline", action="store_true", help="only extract from --cache")
    args = cli.parse_args()
    if args.offline and (not args.cache or not args.cache.is_dir()):
        cli.error("--offline requires an existing --cache directory")
    if args.cache:
        args.cache.mkdir(parents=True, exist_ok=True)
    root = args.root.absolute()
    items = json.loads(LOCK.read_text())
    # Fetch the large compiler last, keeping smaller dependencies ready for retries.
    items.sort(key=lambda item: "subdir" in item)
    for item in items:
        dest = root / item["path"] / item.get("subdir", "")
        if args.action == "fetch" and not (dest.exists() or dest.is_symlink()):
            fetch(dest, item, args.cache, args.offline)
        else:
            check(dest, item)


if __name__ == "__main__":
    main()
