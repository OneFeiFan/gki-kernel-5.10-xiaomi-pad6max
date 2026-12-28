#!/usr/bin/env python3
"""Local regressions for the import policy. No commits, downloads or kernel builds."""
from contextlib import redirect_stdout
from io import StringIO
import hashlib
import json
from types import SimpleNamespace
import os
from pathlib import Path
import shutil
import tempfile
import unittest
from unittest.mock import patch

import patch_series as series
from check_patch_build import verify_config, verify_symbols


class SeriesTests(unittest.TestCase):
    def test_order_and_boundaries(self):
        generic, _ = series.plan("generic")
        android, count = series.plan("android")
        self.assertEqual(list(generic), list(android)[:count])
        self.assertEqual(list(android)[count:], ["0047", "0048"])
        self.assertEqual(len(generic), 59)
        self.assertEqual(len(android), 61)

    def test_invalid_selections(self):
        for profile, names, error in [
            ("android", ["0001b", "0005"], "0004"),
            ("android", ["0003b"], "0001b"),
            ("android", ["0009"], "0008"),
            ("android", ["0042"], "0041"),
            ("android", ["0001b", "0014", "0016"], "0015"),
            ("android", ["0001b", "0017"], "0016"),
            ("android", ["0001b", "0014", "0015", "0016", "0047"], "0017"),
            ("android", ["0001b", "0048"], "0047"),
            ("android", ["0013a", "0013a"], "duplicate"),
            ("android", ["9999"], "Unknown"),
            ("generic", ["0047"], "unavailable"),
            ("fki", ["0001a"], "complete Android"),
        ]:
            with self.subTest(ids=names), self.assertRaisesRegex(SystemExit, error):
                series.plan(profile, names)

    def test_metadata_and_order(self):
        chosen, _ = series.plan("android", ["0005", "0004", "0001b"])
        self.assertEqual(list(chosen), ["0001b", "0004", "0005"])
        with patch.dict(series.LOCK, requires={}):
            with self.assertRaisesRegex(SystemExit, "disagrees"):
                series.plan("android")

    def test_supplied_config(self):
        chosen, _ = series.plan("android", ["0001b", "0004", "0005"])
        from check_patch_build import declared_config
        values = declared_config(chosen)
        values["CONFIG_ARM64"] = "y"
        del values["CONFIG_IP_VS_PE_SIP"]
        with tempfile.TemporaryDirectory() as tmp, redirect_stdout(StringIO()):
            config = Path(tmp) / ".config"
            def write(settings):
                config.write_text("".join(f"{k}={v}\n" for k, v in settings.items()))
            write(values)
            verify_config(chosen, config, "android")
            for key, value in [("CONFIG_NET_CLS_CGROUP", "m"), ("CONFIG_CGROUP_DEVICE", "n"),
                               ("CONFIG_IP_VS_PE_SIP", "y"), ("CONFIG_NF_CONNTRACK_SIP", "y"),
                               ("CONFIG_FKI", "y")]:
                write({**values, key: value})
                with self.assertRaisesRegex(SystemExit, key):
                    verify_config(chosen, config, "android")
            write(values)
            with self.assertRaisesRegex(SystemExit, "CONFIG_FKI"):
                verify_config(chosen, config, "fki")

    def test_bad_symbols(self):
        with tempfile.TemporaryDirectory() as tmp:
            file = Path(tmp) / "vmlinux.symvers"
            file.write_bytes(b"")
            with self.assertRaisesRegex(SystemExit, "Export table"):
                verify_symbols(file, "android")

    def test_split_hunks_on_stock(self):
        # Test the physical diff independently of earlier defconfig changes.
        # Real selections still pass through plan(), including the ABI and config rules.
        source = os.environ.get("ACK_GIT")
        with tempfile.TemporaryDirectory() as root:
            db = Path(root) / "index.git"
            series.git(root, "init", "-q", "--bare", str(db))
            series.base_index(db, source)
            files, _ = series.read_series()
            for key, file in files.items():
                if not (key[-1].isalpha() or key == "0025"):
                    continue
                with self.subTest(key=key):
                    series.git(db, "mailinfo", "msg", "diff", data=file.read_bytes())
                    series.git(db, "apply", "--cached", "--check", "--whitespace=nowarn", "diff")
            with patch.dict(series.LOCK["trees"], android="invalid"):
                with self.assertRaisesRegex(SystemExit, "unexpected source tree"):
                    series.check_tree(db, "android")

    def test_fixes_require_complete_series(self):
        for mode, subset in [("generic", None), ("android", ["0001a"]), ("fki", ["0048"])]:
            with self.subTest(mode=mode), self.assertRaisesRegex(SystemExit, "entire Android or FKI"):
                series.replay(SimpleNamespace(fixes=True, profile=mode, only=subset))

    def test_fixes_integrity(self):
        with tempfile.TemporaryDirectory() as tmp, redirect_stdout(StringIO()):
            root = Path(tmp).resolve()
            fixes = root / "patches/fixes"
            fixes.mkdir(parents=True)
            db = root / "db"
            series.git(root, "init", "-q", "--bare", str(db))
            manifest = {"epoch": 1, "trees": {}}
            for group, stem, mode in [("common", "01-common", "android"), ("fki", "02-host", "fki")]:
                name = stem + ".diff"
                data = (f"diff --git a/{stem} b/{stem}\nnew file mode 100644\n"
                        f"--- /dev/null\n+++ b/{stem}\n@@ -0,0 +1 @@\n+ok\n").encode()
                (fixes / name).write_bytes(data)
                manifest[group] = [{"file": name, "sha256": hashlib.sha256(data).hexdigest()}]
                series.git(db, "apply", "--cached", "-", data=data)
                manifest["trees"][mode] = series.git_text(db, "write-tree")
            lock = fixes / "series.json"
            lock.write_text(json.dumps(manifest))
            with patch.object(series, "PATCHES", fixes.parent):
                for mode in ("android", "fki"):
                    series.git(db, "read-tree", "--empty")
                    self.assertEqual(series.apply_fixes(db, mode), manifest["trees"][mode])
                series.git(db, "read-tree", "--empty")
                manifest["trees"]["android"] = "0" * 40
                lock.write_text(json.dumps(manifest))
                with self.assertRaisesRegex(SystemExit, "Unexpected fixed tree"):
                    series.apply_fixes(db, "android")
                (fixes / "01-common.diff").write_bytes(b"changed")
                with self.assertRaisesRegex(SystemExit, "Changed fix"):
                    series.apply_fixes(db, "android")
                (fixes / "03-extra.diff").touch()
                with self.assertRaisesRegex(SystemExit, "Unlisted"):
                    series.apply_fixes(db, "android")

    def test_shared_fix_after_host_fix(self):
        with tempfile.TemporaryDirectory() as tmp, redirect_stdout(StringIO()):
            fixes = Path(tmp).resolve() / "fixes"
            fixes.mkdir()
            entries = []
            for name in ("01-base.diff", "02-host.diff", "03-shared.diff"):
                data = name.encode()
                (fixes / name).write_bytes(data)
                entries.append({"file": name, "sha256": hashlib.sha256(data).hexdigest()})
            lock = fixes / "series.json"
            record = {"epoch": 1, "trees": {"android": "a", "fki": "b"},
                      "common": entries[::2], "fki": entries[1:2]}
            lock.write_text(json.dumps(record))
            with patch.object(series, "PATCHES", fixes.parent), patch.object(series, "git") as git:
                for profile, order in (("android", [0, 2]), ("fki", [0, 1, 2])):
                    git.reset_mock()
                    git.side_effect = [b""] * len(order) + [record["trees"][profile].encode()]
                    series.apply_fixes(None, profile)
                    self.assertEqual([call.kwargs["data"].decode() for call in git.call_args_list[:-1]],
                                     [entries[i]["file"] for i in order])
                record["common"].reverse()
                lock.write_text(json.dumps(record))
                with self.assertRaisesRegex(SystemExit, "unordered"):
                    series.apply_fixes(None, "fki")

    def test_fixed_worktree(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp).resolve()
            db = root / "db"
            source = root / "source"
            source.mkdir()
            series.git(root, "init", "-q", "--bare", str(db))
            (source / "file").write_text("match\n")
            series.git(source, "--git-dir=" + str(db), "--work-tree=" + str(source), "add", "file")
            tree = series.git_text(db, "write-tree")
            series.git(db, "read-tree", tree)
            with patch.object(series, "ROOT", root):
                series.check_fixed_source(db, tree)
                (source / "new").touch()
                with self.assertRaisesRegex(SystemExit, "new"):
                    series.check_fixed_source(db, tree)
                (source / "new").unlink()
                (source / "file").write_text("drift\n")
                with self.assertRaisesRegex(SystemExit, "file"):
                    series.check_fixed_source(db, tree)

    def test_manifest_damage(self):
        with tempfile.TemporaryDirectory() as root:
            d = Path(root) / "patches"
            shutil.copytree(series.PATCHES, d)
            order = (d / "series").read_text()
            (d / "series").write_text(order.splitlines()[1] + "\n" + order)
            with self.assertRaisesRegex(SystemExit, "extend"):
                series.read_series(d)
            (d / "series").write_text(order)
            first = d / order.splitlines()[0]
            first.unlink()
            with self.assertRaisesRegex(SystemExit, "Missing"):
                series.read_series(d)


if __name__ == "__main__":
    unittest.main()
