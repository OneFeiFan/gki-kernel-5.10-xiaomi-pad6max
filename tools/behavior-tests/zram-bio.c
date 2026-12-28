// SPDX-License-Identifier: GPL-2.0-only
/* Exercise the actual observation path without submitting IO or starting a worker. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define __read_mostly
#define READ_ONCE(v) (v)
#define WRITE_ONCE(v, n) ((v) = (n))
#define likely(v) (v)
#define scnprintf snprintf
#define PAGE_SIZE 4096
#define MAX_KSWAPD_THREADS 2
#define SWP_BLKDEV 1
#define SWP_VALID 2
#define SWP_WRITEOK 4
#define SWP_FS_OPS 8
#define SWP_SYNCHRONOUS_IO 16
#define WB_SYNC_NONE 0
#define REQ_OP_WRITE 1
#define REQ_SWAP 2
#define REQ_SYNC 4
#define REQ_BACKGROUND 8
#define REQ_CGROUP_PUNT 16
#define PageAnon(p) ((p)->anon)
#define PageLocked(p) ((p)->locked)
#define PageSwapCache(p) ((p)->swapcache)
#define PageWriteback(p) ((p)->writeback)
#define PageCompound(p) ((p)->compound)
#define numa_node_id() 0
#define NODE_DATA(nid) (&node)
#define current_is_kswapd() (current->kswapd)
#define spin_lock(l) do { assert(!*(l)); *(l) = true; } while (0)
#define spin_unlock(l) do { assert(*(l)); *(l) = false; } while (0)
#define kfifo_avail(p) (assert(kcompress_data[0].producer_lock && kcompress_data[0].accepting), *(p))
typedef long long atomic64_t;
#define atomic64_inc(p) (++*(p))
#define atomic64_read(p) (*(p))
struct kernel_param { int unused; };
struct task { bool kswapd, plug, bio_list; };
typedef struct { struct task *kswapd, *mkswapd[MAX_KSWAPD_THREADS]; } pg_data_t;
static pg_data_t node;
static struct task primary = {true}, secondary = {true}, worker = {true}, direct;
static struct task *current = &primary;
static struct kcompress_t { bool producer_lock, accepting; size_t kcompress_fifo; } kcompress_data[1];
static const int zram_wb_devops = 1, zram_devops = 2, other_ops = 3;
struct gendisk { const int *fops; };
struct page { bool anon, swapcache, locked, writeback, compound; };
struct swap_info_struct { unsigned long flags; };
struct writeback_control { int sync_mode; bool for_sync, for_reclaim; };
struct bio { struct gendisk *bi_disk; int bi_opf; void *bi_blkg; };

static int kstrtouint(const char *val, unsigned int base, unsigned int *out)
{
    char *end;
    *out = strtoul(val, &end, base);
    return *end || end == val ? -EINVAL : 0;
}

/* FUNCTIONS */

int main(void)
{
    char buf[PAGE_SIZE];
    struct gendisk disk = {&zram_wb_devops};
    struct swap_info_struct si = {SWP_BLKDEV | SWP_VALID | SWP_WRITEOK};
    struct writeback_control wbc = {.for_reclaim = true};
    struct bio bio = {&disk, REQ_OP_WRITE | REQ_SWAP, &disk};
    struct page page = {true, true, true};
    struct kcompress_t *kc = &kcompress_data[0];
    struct zram_bio_counts *c = &zram_counts;

#define OBSERVE() do { observe_zram_bio(&page, &si, &wbc, &bio); assert(!kc->producer_lock); } while (0)
#define TRY(field, val, counter) do { \
    __typeof__(field) saved = (field); \
    atomic64_t before = c->counter; \
    (field) = (val); OBSERVE(); (field) = saved; \
    assert(c->counter == before + 1); \
} while (0)
    node.kswapd = &primary;
    node.mkswapd[1] = &secondary;
    OBSERVE();
    assert(!c->backed && !zram_bio);
    assert(zram_bio_stats_set("1", NULL) == -EPERM);
    assert(zram_bio_set("2", NULL) == -EINVAL && !zram_bio);
    assert(zram_bio_set("bad", NULL) == -EINVAL && !zram_bio);
    assert(!zram_bio_set("1", NULL) && zram_bio == 1);
    disk.fops = &other_ops;
    OBSERVE();
    disk.fops = &zram_devops;
    OBSERVE();
    assert(!c->backed);
    disk.fops = &zram_wb_devops;
    TRY(si.flags, si.flags | SWP_SYNCHRONOUS_IO, sync);
    TRY(wbc.sync_mode, 1, sync);
    TRY(wbc.for_sync, true, sync);
    TRY(bio.bi_opf, bio.bi_opf | REQ_SYNC, sync);
    TRY(wbc.for_reclaim, false, source);
    TRY(current, &direct, source);
    TRY(current, &worker, source);
    TRY(si.flags, si.flags & ~SWP_WRITEOK, filtered);
    TRY(si.flags, si.flags & ~SWP_VALID, filtered);
    TRY(si.flags, si.flags & ~SWP_BLKDEV, filtered);
    TRY(si.flags, si.flags | SWP_FS_OPS, filtered);
    TRY(bio.bi_opf, bio.bi_opf | REQ_BACKGROUND, filtered);
    TRY(bio.bi_opf, bio.bi_opf | REQ_CGROUP_PUNT, filtered);
    TRY(page.anon, false, filtered);
    TRY(page.swapcache, false, filtered);
    TRY(page.locked, false, filtered);
    TRY(page.writeback, true, filtered);
    TRY(page.compound, true, filtered);
    TRY(current, &secondary, offline);
    kc->accepting = true;
    kc->kcompress_fifo = sizeof(struct page *) - 1;
    OBSERVE();
    assert(c->full == 1 && kc->kcompress_fifo == sizeof(struct page *) - 1);
    kc->kcompress_fifo = sizeof(struct page *);
    primary.plug = primary.bio_list = true;
    TRY(bio.bi_blkg, NULL, ready);
    assert(kc->kcompress_fifo == sizeof(struct page *) && kc->accepting);
    assert(c->backed == c->source + c->sync + c->filtered + c->eligible);
    assert(c->eligible == c->offline + c->full + c->ready);
    assert(zram_bio_stats_get(buf, NULL) > 0);
    assert(!strcmp(buf, "enabled 1\nbacked 21 source 3 sync 4 filtered 11 eligible 3 "
                        "plug 1 nested 1 blkg 2 offline 1 full 1 ready 1\n"));
    assert(!zram_bio_set("0", NULL));
    OBSERVE();
    assert(c->backed == 21 && page.locked && !page.writeback);
    assert(zram_bio_stats_get(buf, NULL) > 0 && !strncmp(buf, "enabled 0\n", 10));
    puts("writeback ZRAM BIO observation, task filtering and FIFO snapshots OK");
}
