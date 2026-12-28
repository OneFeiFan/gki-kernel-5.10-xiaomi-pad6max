/* Run the real admission and worker code with a single manual workqueue. */
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
typedef uint64_t u64;
typedef unsigned int gfp_t;
struct work_struct { int unused; };
struct mem_cgroup { int root; };
struct reclaim_state { unsigned long reclaimed_slab; };
struct scan_control {
    int order, priority, may_writepage, may_swap, hibernation_mode, targeted;
    gfp_t gfp_mask;
    unsigned long nr_reclaimed;
};
typedef struct { int node_id, kswapd, kswapd_failures; } pg_data_t;
struct file_reclaim_queue { int wq, pending, busy, slab_busy; };
static struct file_reclaim_queue file_queues[1] = {{.wq = 1}};
static bool hooked, allow;
static int current, calls;
static unsigned long jiffies = 1;
static struct reclaim_state *state_ptr;
#define __GFP_FS 1
#define __GFP_IO 2
#define DEF_PRIORITY 12
#define MAX_NUMNODES 1
#define SWAP_CLUSTER_MAX 32
#define HZ 250
#define module_param_named(...)
#define MODULE_PARM_DESC(...)
#define READ_ONCE(x) (x)
#define spin_lock(l)
#define spin_unlock(l)
#define time_before(x,y) ((long)((x)-(y)) < 0)
#define queue_work(q,w) (allow)
#define cgroup_reclaim(s) ((s)->targeted)
#define mem_cgroup_is_root(m) ((m)->root)
#define trace_android_vh_shrink_slab_bypass_enabled() (hooked)
#define container_of(p,t,m) ((t *)((char *)(p) - offsetof(t,m)))
#define fs_reclaim_acquire(x)
#define fs_reclaim_release(x)
#define memalloc_noreclaim_save() 0
#define memalloc_noreclaim_restore(x)
#define set_task_reclaim_state(t,s) (state_ptr = (s))
static unsigned long shrink_slab(gfp_t mask, int nid, struct mem_cgroup *m, int priority)
{
    assert(mask == 3 && nid == 0 && m && m->root && priority == 12);
    state_ptr->reclaimed_slab = 5;
    calls++;
    return 1;
}
/* FUNCTIONS */

int main(void)
{
    pg_data_t node = {.kswapd = 1};
    struct mem_cgroup root = {1}, other = {0};
    struct scan_control sc = {.gfp_mask = 3, .may_swap = 1, .may_writepage = 1,
                              .priority = 12, .nr_reclaimed = 32};
    struct yudi_slab_work *job = slab_jobs;
#define submit() yudi_defer_slab(&node, &sc, &root)
    current = 1;
    assert(!submit());
    async_slab = allow = true;
    current = 2;
    assert(!submit());
    current = 1;
    assert(!yudi_defer_slab(&node, &sc, &other));
    sc.targeted = 1;
    assert(!submit());
    sc.targeted = 0;
    hooked = true;
    assert(!submit() && job->vendor == 1);
    hooked = false;
    sc.priority = 9;
    assert(!submit());
    sc.priority = 12;
    sc.nr_reclaimed--;
    assert(!submit() && job->pressure == 2);
    sc.nr_reclaimed++;
    file_queues[0].pending = 1;
    assert(!submit());
    file_queues[0].pending = 0;
    file_queues[0].busy = 1;
    assert(!submit());
    file_queues[0].busy = 0;
    allow = false;
    assert(!submit() && !file_queues[0].slab_busy && !job->queued);
    allow = true;
    assert(submit() && file_queues[0].slab_busy && job->queued == 1);
    assert(!submit());
    async_slab = false;
    sc.priority = 10;
    yudi_slab_worker(&job->work);
    assert(calls == 1 && !state_ptr && job->completed == 1 && !file_queues[0].slab_busy);
    assert(job->pages == 5 && sc.nr_reclaimed == 32);
    async_slab = true;
    assert(!submit() && job->limited == 1);
    jiffies += HZ;
    file_queues[0].wq = 0;
    assert(!submit());
    return 0;
}
