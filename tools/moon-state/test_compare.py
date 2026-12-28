"""Offline tests. All paths in collect.sh are redirected to a synthetic tree."""
from pathlib import Path
from subprocess import check_output
from tempfile import TemporaryDirectory
import unittest

from compare import compare

HERE = Path(__file__).resolve().parent


class TestSnapshots(unittest.TestCase):
    def setUp(self):
        tmp = TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.before = self.snapshot(1)
        self.after = self.snapshot(2)

    def snapshot(self, n):
        files = {
            "proc/sys/kernel/random/boot_id": "one",
            "proc/sys/kernel/osrelease": "yudi",
            "proc/uptime": f"{n}.00 15.67",
            "proc/swaps": "Filename Type Size Used Priority\n/dev/block/zram0 partition 4096 10 -1",
            "proc/vmstat": f"pswpout {n}\npgmajfault 9\nnr_free_pages 45",
            "proc/pressure/memory": f"some avg10=0.00 avg60=0.00 avg300=0.00 total={n * 5}",
            "proc/yudi_async_slab": "enabled 1 vendor_hooks 0\n"
                f"node 0 busy 0 queued {n} completed {n} pages {n} pressure 1 occupied 0 limited 0 vendor 0",
            "proc/yudi_iorap": f"enabled 1 busy 0 starts {n} pages {n} saved {n} cleared 0 "
                f"expired 0 misses 0 pressure 1 delivered {n}",
            "proc/yudi_page_policy": "look_enabled 1\nlook_vendor 0\nmapped_enabled 1\nmapped_vendor 0\n"
                f"look_scanned {n}\nlook_matched {n}\nlook_promoted {n}\n"
                f"mapped_candidates {n}\nmapped_promoted {n}\nmapped_kept {n}",
            "proc/yudi_async_reclaim": "enabled 1\nprovider_allowed 1\ndedicated 1\navoid_high 1\nfifo 0\n"
                f"node 0 online 1 limit 512 pending 0 busy 1 peak 11 handled {n} reclaimed 0 rejected 3 "
                f"thread_ready 1 dedicated_runs {n} affinity_runs {n} fifo_runs 0 restore_errors 0",
            "sys/module/rmap/parameters/yudi_look_around_stats":
                f"enabled 1\nvendor_hooks 0\nprovider_allowed 1\nsamples {n}",
            "sys/module/page_io/parameters/zram_bio_stats":
                f"enabled 1\nbacked {n} source 0 sync 0 filtered 0 eligible {n} "
                f"plug {n} nested 0 blkg 0 offline 0 full 0 ready {n}",
            "dev/binderfs/binder_logs/stats": "proc 321\nyudi_sched vendor_hooks 0\n"
                f"yudi_sched 1 chain {n} named 1 surface 2\nyudi_sched blocked 0 preserved 0 requests 4 boosts 1",
            "sys/block/zram0/backing_dev": "/dev/private/excluded",
            "sys/block/zram0/mm_stat": f"4096 1888 4096 0 8192 1 5 {4-n} 0",
            "sys/block/zram0/bd_stat": f"4 5 {n} 0 1 0",
            "sys/block/zram0/io_stat": "0 0 0 0",
            "sys/block/zram1/backing_dev": "none",
        }
        for file, content in files.items():
            path = self.root / file
            path.parent.mkdir(exist_ok=True, parents=True)
            path.write_text(content + "\n")
        target = self.root / str(n)
        target.write_bytes(check_output(["sh", str(HERE / "collect.sh"), str(self.root)]))
        return target

    def test_fields(self):
        raw = self.before.read_text()
        for hidden in ("/dev/private", "proc 321", "nr_free_pages"):
            self.assertNotIn(hidden, raw)
        results = {key: (x, y, delta) for key, x, y, delta in compare(self.before, self.after)}
        for field in ("yudi_sched.chain", "look.samples", "bio.eligible", "reclaim.0.handled",
                      "policy.look_promoted", "policy.mapped_kept", "reclaim.0.dedicated_runs",
                      "slab.0.queued", "slab.0.completed", "slab.0.pages", "iorap.delivered",
                      "iorap.starts", "iorap.saved", "reclaim.0.affinity_runs", "pswpout", "zram0.bd_writes_4K"):
            self.assertEqual(results[field], (1, 2, 1))
        for field in ("policy.look_enabled", "policy.mapped_enabled", "reclaim.0.thread_ready",
                      "iorap.enabled", "slab.enabled", "reclaim.avoid_high", "reclaim.dedicated"):
            self.assertEqual(results[field], ("1", "1", "-"))
        self.assertEqual(results["psi.some_us"], (5, 10, 5))
        self.assertEqual(results["zram0.huge_pages"], ("3", "2", "-"))
        for attr in ("active", "backing"):
            self.assertEqual(results["zram0." + attr], ("yes", "yes", "-"))
            self.assertEqual(results["zram1." + attr], ("no", "no", "-"))
        self.assertEqual(results["zram1.mm_stat"], ("?", "?", "-"))

    def test_reject(self):
        text = self.after.read_text()
        for old, new in (("boot one", "boot two"), ("boot one", "boot ?"),
                         ("kernel yudi", "kernel other"), ("start 2.00", "start 1.00"),
                         ("start 2.00", "start nan"), ("pswpout 2", "pswpout 0"),
                         ("slab enabled 1", "slab enabled 0"),
                         ("iorap enabled 1", "iorap enabled 0"),
                         ("slab enabled 1 vendor_hooks 0", "slab enabled 1 vendor_hooks 1"),
                         ("policy look_enabled 1", "policy look_enabled 0"),
                         ("policy mapped_vendor 0", "policy mapped_vendor 1"),
                         ("thread_ready 1", "thread_ready 0"), ("reclaim fifo 0", "reclaim fifo 1"),
                         ("reclaim dedicated 1", "reclaim dedicated 0"),
                         ("bio enabled 1", "bio enabled 0"), ("zram0.backing yes", "zram0.backing no"),
                         ("pswpout 2", "pswpout 2\npswpout 2"), ("mm_stat 4096", "mm_stat 0 4096")):
            with self.subTest(new=new):
                self.assertIn(old, text)
                self.after.write_text(text.replace(old, new))
                with self.assertRaises(ValueError):
                    compare(self.before, self.after)


if __name__ == "__main__":
    unittest.main()
