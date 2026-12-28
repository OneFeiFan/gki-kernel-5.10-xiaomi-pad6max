#!/usr/bin/env python3
"""Validate, apply and optionally export the yudi ACK patch series."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
PATCHES = ROOT / "patches"
LOCK = json.loads((PATCHES / "series.json").read_text())
DEFCONFIG = "arch/arm64/configs/gki_defconfig"


def require(condition, message):
    if not condition:
        raise SystemExit(message)


def git(repo, *args, data=None):
    # Do not inherit an active index, worktree or alternate object database.
    env = {k: v for k, v in os.environ.items() if not k.startswith("GIT_")}
    env.update(GIT_CONFIG_NOSYSTEM="1", GIT_CONFIG_GLOBAL="/dev/null",
               GIT_NO_REPLACE_OBJECTS="1", GIT_OPTIONAL_LOCKS="0")
    return subprocess.run(["git", "-C", repo, *args], input=data, env=env,
                          stdout=subprocess.PIPE, check=True).stdout


def git_text(repo, *args):
    return git(repo, *args).decode().strip()


def read_series(directory=PATCHES):
    generic = (directory / "series").read_text().splitlines()
    android = (directory / "series.xiaomi").read_text().splitlines()
    require(generic and android[:len(generic)] == generic and len(android) > len(generic),
            "series.xiaomi must extend the exact generic series")
    files = {}
    for i, path in enumerate(android):
        match = re.fullmatch(r"([a-z0-9-]+)/(\d{4}[a-z]?)-[a-z0-9.-]+\.patch", path)
        require(match and (match[1] == "xiaomi") == (i >= len(generic)),
                f"Invalid series path or partition: {path}")
        key = match[2]
        file = directory / path
        require(file.is_file() and file.resolve() == directory.resolve() / path,
                f"Missing or indirect patch: {path}")
        require(key not in files, f"Duplicate patch: {key}")
        files[key] = file
    require(list(files) == sorted(files), "Patch IDs must be in ascending order")
    require(set(files.values()) == set(directory.glob("*/*.patch")), "Unlisted patch files")
    require(LOCK["requires"].keys() <= files.keys(), "Unknown patch in dependency table")
    return files, len(generic)


def plan(profile, only=None, directory=PATCHES):
    require(profile in LOCK["trees"], f"Unknown profile {profile}")
    files, count = read_series(directory)
    allowed = list(files)[:count] if profile == "generic" else list(files)
    if only is not None:
        require(profile != "fki", "FKI requires the complete Android series")
        require(only and len(set(only)) == len(only), "Empty or duplicate selection")
        require(set(only) <= set(allowed), f"Unknown or unavailable IDs: {sorted(set(only)-set(allowed))}")
        allowed = [key for key in allowed if key in only]
    selected = {}
    for key in allowed:
        raw = files[key].read_bytes()
        header = raw.split(b"\n---\n", 1)[0].split(b"Original commit messages:", 1)[0]
        match = re.search(rb"^Depends-On: (.+)$", header, re.M)
        require(match, f"{key}: missing Depends-On")
        deps = LOCK["requires"].get(key, {})
        stated = set(re.findall(r"(?<!\d)\d{4}[a-z]?(?!\d)", match[1].decode().split("（")[0]))
        require(stated == {p for group in deps.values() for p in group},
                f"{key}: Depends-On disagrees with series.json")
        for reason, group in deps.items():
            for dep in group:
                require(dep in selected, f"{key} requires {dep} ({reason})")
        if b"+++ b/arch/arm64/configs/gki_defconfig\n" in raw and key != "0001a":
            require("0001b" in selected, f"{key} requires 0001b (ACK defconfig policy)")
        selected[key] = raw
    return selected, count


def base_index(db, ack_repo):
    repo = ack_repo if ack_repo else ROOT
    objects = git_text(repo, "rev-parse", "--path-format=absolute", "--git-path", "objects")
    require("\n" not in objects, "Invalid Git object path")
    (db / "objects/info/alternates").write_text(objects + "\n")
    if ack_repo:
        # Use the ACK object store alone, independent of the Android source snapshot.
        git(db, "read-tree", LOCK["ack_commit"])
        origin = LOCK["ack_commit"]
    else:
        # Offline bootstrap for clones without ACK history. Never reverse current patches.
        ref = LOCK["bootstrap_commit"]
        git(db, "read-tree", ref + ":source")
        names = git_text(db, "show", ref + ":patches/series.xiaomi").splitlines()
        for name in reversed(names):
            raw = git(db, "show", ref + ":patches/" + name)
            git(db, "apply", "--cached", "-R", "--whitespace=nowarn", "-", data=raw)
        origin = "offline bootstrap from " + ref
    tree = git_text(db, "write-tree")
    require(tree == LOCK["ack_tree"], f"Wrong ACK base: {tree}")
    print(f"ACK {tree} ({origin})", flush=True)


def check_tree(db, profile):
    tree = git_text(db, "write-tree")
    require(tree == LOCK["trees"][profile], f"{profile}: unexpected source tree {tree}")
    print(f"{profile} {tree}", flush=True)
    return tree


def check_fixed_source(db, tree):
    """Compare the live Android tree to the reconstructed tree, without touching its index."""
    source = ROOT / "source"
    opts = ["--git-dir=" + str(db), "--work-tree=" + str(source)]
    changed = git(source, *opts, "diff", "--no-ext-diff", "--name-only", tree, "--", ".")
    extra = git(source, *opts, "ls-files", "--others", "--exclude-standard")
    require(not changed and not extra,
            "source/ differs from Android fixes:\n" + (changed + extra).decode(errors="replace"))


def apply_fixes(db, profile):
    directory = PATCHES / "fixes"
    require(directory.resolve() == directory and not (directory / "series.json").is_symlink(),
            "Indirect fixes directory or manifest")
    manifest = json.loads((directory / "series.json").read_text())
    require(type(manifest["epoch"]) is int and manifest["epoch"] > 0, "Invalid fixes epoch")
    # New shared changes may follow a host-only fix. Keep both lists ordered
    # and merge by filename so appending a change never renumbers history.
    common, host = manifest["common"], manifest["fki"]
    names = [item["file"] for item in common + host]
    require(len(set(names)) == len(names) and
            all(group == sorted(group, key=lambda item: item["file"])
                for group in (common, host)), "Duplicate or unordered fix")
    require(set(names) == {p.name for p in directory.glob("*.diff")}, "Unlisted or missing fix")
    selected = sorted(common + (host if profile == "fki" else []),
                      key=lambda item: item["file"])
    for item in selected:
        name = item["file"]
        require(re.fullmatch(r"[0-9]{2}-[a-z0-9-]+\.diff", name), "Invalid fix filename")
        path = directory / name
        require(path.is_file() and not path.is_symlink(), f"Missing or indirect fix: {name}")
        data = path.read_bytes()
        require(hashlib.sha256(data).hexdigest() == item["sha256"], f"Changed fix: {name}")
        git(db, "apply", "--cached", "--whitespace=error", "-", data=data)
    tree = git_text(db, "write-tree")
    require(tree == manifest["trees"][profile], f"Unexpected fixed tree: {tree}")
    print(f"Applied {len(selected)} fixes, {profile} tree {tree}", flush=True)
    return tree


def replay(args):
    require(not args.fixes or (args.profile in ("android", "fki") and not args.only),
            "Fixes require the entire Android or FKI series")
    selected, count = plan(args.profile, args.only)
    if args.export:
        require(not os.path.lexists(args.export), "Export destination already exists")
        require(not args.export.resolve().is_relative_to(ROOT), "Export outside this repository")
        if args.ack_repo:
            require(not args.export.resolve().is_relative_to(args.ack_repo.resolve()),
                    "Export outside the ACK repository")
    with tempfile.TemporaryDirectory(prefix="yudi-patches-") as tmp:
        db = Path(tmp) / "index.git"
        git(tmp, "init", "-q", "--bare", str(db))
        base_index(db, args.ack_repo)
        for n, (key, raw) in enumerate(selected.items(), 1):
            try:
                git(db, "mailinfo", "message", "diff", data=raw)
                git(db, "apply", "--cached", "--whitespace=nowarn", "diff")
            except subprocess.CalledProcessError as exc:
                raise SystemExit(f"Import stopped at {key}") from exc
            if not args.only and n == count:
                tree = check_tree(db, "generic")
        if args.only:
            tree = git_text(db, "write-tree")
            print(f"Partial {tree} ({', '.join(selected)}) - no release or ABI guarantee")
        elif args.profile != "generic":
            tree = check_tree(db, "android")
            if args.profile == "fki":
                ref = LOCK["fki_commit"]
                overlay = git(ROOT, "show", ref + ":" + LOCK["fki_patch"])
                git(db, "apply", "--cached", "--whitespace=nowarn", "-", data=overlay)
                tree = check_tree(db, "fki")
        if not args.only and args.profile != "generic":
            ref = LOCK[args.profile + "_commit"]
            require(tree == git_text(ROOT, "rev-parse", ref + ":source"), "Published tree mismatch")
        if args.fixes:
            tree = apply_fixes(db, args.profile)
            if args.profile == "android":
                check_fixed_source(db, tree)
        if args.expect_tree:
            require(tree == args.expect_tree, "Selected revision and patch results disagree")
        if args.export:
            dest = args.export.resolve()
            with tempfile.TemporaryDirectory(dir=dest.parent) as stage:
                work = Path(stage) / "common"
                work.mkdir()
                git(work, "--git-dir=" + str(db), "--work-tree=" + str(work),
                    "checkout-index", "--all")
                require(not os.path.lexists(dest), "Export destination already exists")
                work.rename(dest)
        print(f"Imported {len(selected)} patches" + (" + FKI" if args.profile == "fki" else ""))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("profile", choices=LOCK["trees"])
    parser.add_argument("--ack-repo", type=Path, help="local ACK repository containing the pinned commit")
    parser.add_argument("--export", type=Path, help="new directory for the resulting source tree")
    parser.add_argument("--only", nargs="+", metavar="ID", help="explicit selection in canonical order")
    parser.add_argument("--fixes", action="store_true", help="apply the locked post-release fixes")
    parser.add_argument("--expect-tree", help="also check the build revision's source tree")
    try:
        replay(parser.parse_args())
    except (OSError, subprocess.CalledProcessError) as exc:
        parser.exit(1, f"Patch import failed: {exc}\n")


if __name__ == "__main__":
    main()
