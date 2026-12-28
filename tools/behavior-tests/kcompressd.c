/* One-slot fake FIFO. Trigger the stop condition at the worker wait point. */
#include <assert.h>
#include <limits.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
struct page { int anon, flags; };
struct kcompress_t { bool accepting; struct page *kcompress_fifo; };
static struct kcompress_t kcompress_data[1];
typedef struct { int node_id; } pg_data_t;
struct writeback_control { int sync_mode, nr_to_write, range_start, for_reclaim; long long range_end; };
static struct { int flags; } worker;
static int locked, stop_requested, writes, wakes, pending;
static struct page mock_page = {1, 1};
static int extra_refs;
#define get_page(p) do { assert((p) == &mock_page); extra_refs++; } while (0)
#define put_page(p) do { assert((p) == &mock_page && extra_refs > 0); extra_refs--; } while (0)
#define current (&worker)
#define PF_MEMALLOC 1
#define PF_KSWAPD 2
#define SWP_SYNCHRONOUS_IO 1
#define SWAP_CLUSTER_MAX 32
#define WB_SYNC_NONE 0
#define numa_node_id() 0
#define current_is_kswapd() true
#define PageAnon(p) ((p)->anon)
#define data_race(x) (x)
#define page_swap_info(p) (p)
#define spin_lock(l) do { assert(!locked); locked=1; } while (0)
#define spin_unlock(l) do { assert(locked); locked=0; } while (0)
#define kfifo_avail(q) (assert(locked), *(q)?0:sizeof(void *))
#define kfifo_in(q,p,n) (assert(locked),*(q)=*(p),(n))
#define kfifo_is_empty(q) (!*(q))
#define kfifo_out(q,p,n) (*(q) ? (*(p)=*(q), *(q)=NULL, (n)) : 0)
#define wake_up_interruptible(q) (wakes++)
#define kthread_should_stop() (stop_requested)
static void stop_at_wait(void);
#define wait_event_interruptible(q,cond) do { stop_at_wait(); assert(cond); } while (0)
static void write_page(struct page *p)
{
    assert(p == &mock_page && !locked && !kcompress_data[0].accepting);
    assert(extra_refs == 1);
    writes++;
}
#define __swap_writepage(p,w,c) write_page(p)
/* FUNCTIONS */

static void stop_at_wait(void)
{
    assert(!locked && !stop_requested && kcompress_data[0].accepting);
    if (pending) {
        assert(swap_sched_async_compress(&mock_page));
        assert(extra_refs == 1);
        assert(!swap_sched_async_compress(&mock_page));
        assert(extra_refs == 1);
    }
    stop_requested = 1;
}

int main(void)
{
    pg_data_t node = {0};
    assert(!swap_sched_async_compress(&mock_page));
    assert(!extra_refs);
    for (pending = 0; pending <= 1; pending++) {
        stop_requested = 0;
        assert(kcompressd(&node) == 0);
        assert(!worker.flags && !locked && !kcompress_data[0].kcompress_fifo);
        assert(!extra_refs);
        assert(wakes == pending && writes == pending);
        assert(!swap_sched_async_compress(&mock_page));
        assert(!extra_refs);
    }
    puts("offline fallback, full FIFO, empty stop and drain OK");
}
