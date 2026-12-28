/* Deterministic ownership and queue transitions. No real pages or threads. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
typedef uint64_t u64;
typedef unsigned int gfp_t;
typedef struct { int node_id; long isolated; unsigned long inactive; } pg_data_t;
#define NR_INACTIVE_FILE 1
#define NR_ISOLATED_FILE 2
#define node_page_state(pg,key) ((key)==NR_INACTIVE_FILE ? (pg)->inactive : (unsigned long)(pg)->isolated)
struct scan_control {
    gfp_t gfp_mask;
    int force_deactivate, memcg_low_reclaim;
    int priority, may_unmap, hibernation_mode, target_mem_cgroup, reclaim_state;
};
struct reclaim_stat { int unused; };
struct work_struct { void (*run)(struct work_struct *); };
struct workqueue_struct { struct work_struct *pending; };
struct list_head { struct list_head *next, *prev; };
struct page {
    struct list_head lru;
    unsigned long pfn;
    int maps;
    int anon, swap, dirty, writeback, mlocked, unevictable, mapped, referenced, returned;
};
struct file_reclaim_ctx;
struct yudi_scan;
static unsigned int shrink_page_list(struct list_head *, pg_data_t *, struct scan_control *,
                                     struct reclaim_stat *, bool, struct file_reclaim_ctx *, struct yudi_scan *);
static int locked, vendor, fail_alloc, ptes, inject, calls;
static struct workqueue_struct mock_wq;
static struct page second = {.mapped=1};
#define IS_ENABLED(x) (x)
#define MAX_NUMNODES 1
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x,y) ((x)=(y))
#define DEFINE_SPINLOCK(x) int x
#define spin_lock(l) do { assert(!locked); locked=1; } while (0)
#define spin_unlock(l) do { assert(locked); locked=0; } while (0)
#define module_param_named(...)
#define MODULE_PARM_DESC(...)
#define trace_android_vh_page_trylock_set_enabled() (vendor==1)
#define trace_android_vh_page_trylock_get_result_enabled() (vendor==2)
#define trace_android_vh_page_trylock_clear_enabled() (vendor==3)
#define trace_android_vh_do_page_trylock_enabled() (vendor==4)
#define trace_android_vh_handle_failed_page_trylock_enabled() (vendor==5)
#define trace_android_vh_page_should_be_protected(...)
#define trace_android_vh_page_trylock_set(...)
#define trace_android_vh_check_page_look_around_ref(...)
#define trace_android_vh_page_trylock_get_result(...)
#define page_referenced(p,locked,memcg,flags) (*(flags)=0,ptes)
#define TestClearPageReferenced(p) ((p)->referenced ? ((p)->referenced=0,1):0)
#define SetPageReferenced(p) ((p)->referenced=1)
#define VM_LOCKED 1
#define VM_EXEC 2
#define __GFP_FS 1
#define __GFP_IO 2
#define GFP_KERNEL 3
#define DEF_PRIORITY 12
#define cgroup_reclaim(s) ((s)->target_mem_cgroup)
#define PageAnon(p) ((p)->anon)
#define PageSwapBacked(p) ((p)->swap)
#define page_mapping(p) (p)
#define page_mapped(p) ((p)->mapped)
#define PageDirty(p) ((p)->dirty)
#define PageWriteback(p) ((p)->writeback)
#define PageMlocked(p) ((p)->mlocked)
#define PageUnevictable(p) ((p)->unevictable)
#define max(a,b) ((a)>(b)?(a):(b))
#define unlikely(x) (x)
#define container_of(p,t,m) ((t *)((char *)(p)-offsetof(t,m)))
#define INIT_LIST_HEAD(h) ((h)->next=(h)->prev=(h))
#define LIST_HEAD(h) struct list_head h={&h,&h}
#define list_empty(h) ((h)->next==(h))
#define lru_to_page(h) container_of((h)->prev,struct page,lru)
static void list_add_tail(struct list_head *p, struct list_head *h)
{
    p->prev=h->prev; p->next=h; h->prev->next=p; h->prev=p;
}
static void list_del(struct list_head *p)
{
    p->next->prev=p->prev; p->prev->next=p->next;
}
static void list_splice_init(struct list_head *src, struct list_head *dst)
{
    assert(locked && list_empty(dst));
    if (!list_empty(src)) {
        dst->next=src->next; dst->prev=src->prev;
        dst->next->prev=dst; dst->prev->next=dst; INIT_LIST_HEAD(src);
    }
}
#define INIT_WORK(w,f) ((w)->run=(f))
#define alloc_workqueue(...) (fail_alloc ? NULL : &mock_wq)
#define queue_work(q,w) do { assert(locked); (q)->pending=(w); } while (0)
static void drain(struct workqueue_struct *q)
{
    struct work_struct *work=q->pending;
    assert(!locked && work);
    q->pending=NULL;
    work->run(work);
}
#define destroy_workqueue(q) do { if ((q)->pending) drain(q); } while (0)
#define pr_warn(...)
#define fs_reclaim_acquire(mask)
#define fs_reclaim_release(mask)
#define memalloc_noreclaim_save() 0
#define memalloc_noreclaim_restore(x)
#define set_task_reclaim_state(t,s)
#define mod_node_page_state(pg,stat,delta) ((pg)->isolated+=(delta))
#define putback_lru_page(p) do { assert(!locked && !(p)->returned); (p)->returned++; } while (0)
/* Model the existing PTE lock, two frequency classes and two executors. */
#define __maybe_unused
#define lockdep_assert_held(l) assert(*(l))
#define atomic_long_t long
#define ATOMIC_LONG_INIT(n) (n)
#define atomic_long_inc(v) (++*(v))
#define SWAP_CLUSTER_MAX 32UL
#define min(a,b) ((a)<(b)?(a):(b))
#define min_t(t,a,b) min((t)(a),(t)(b))
#define PageSwapCache(p) 0
#define page_mapcount(p) ((p)->maps)
#define page_to_pfn(p) ((p)->pfn)
static int kswapd=1, available=101;
#define current_is_kswapd() kswapd
#define si_mem_available() available
#define totalram_pages() 1000
#define trace_android_vh_page_referenced_check_bypass_enabled() (vendor==6)
#define trace_android_vh_update_page_mapcount_enabled() (vendor==7)
#define trace_android_vh_add_page_to_lrulist_enabled() (vendor==8)
#define trace_android_vh_del_page_from_lrulist_enabled() (vendor==9)
#define trace_android_vh_page_should_be_protected_enabled() (vendor==10)
#define trace_android_vh_mark_page_accessed_enabled() (vendor==11)
#define trace_android_vh_do_traversal_lruvec_enabled() (vendor==12)
#define trace_android_vh_show_mapcount_pages_enabled() (vendor==13)
#define yudi_look_vendor_hooks() (vendor==14)
#define yudi_page_referenced(p,flags,w) (*(flags)=0,ptes)
#define VM_SPECIAL 4
#define VM_HUGETLB 8
#define VM_RAND_READ 16
#define VM_SEQ_READ 32
#define PAGE_SHIFT 12
#define PAGE_ALIGNED(a) (!((a)&4095))
#define PTRS_PER_PTE 512UL
#define pte_index(a) (((a)>>PAGE_SHIFT)&511)
typedef unsigned long pte_t;
#define pte_young(p) ((p)&1)
#define yudi_look_valid(p) ((p)&2)
#define ptep_get(p) (*(p))
#define pte_pfn(p) ((p)>>2)
struct vm_area_struct { unsigned long vm_flags, vm_start, vm_end; int vm_file; };
struct page_vma_mapped_walk {
    struct vm_area_struct *vma;
    unsigned long address;
    pte_t *pte;
    int pmd, *ptl, flags;
};
struct kthread_work { void (*run)(struct kthread_work *); };
struct kthread_worker { struct kthread_work *pending; };
static struct kthread_worker mock_thread;
static int fail_thread;
#define IS_ERR(p) (!(p))
#define kthread_create_worker(...) (fail_thread ? NULL : &mock_thread)
#define kthread_init_work(w,f) ((w)->run=(f))
#define kthread_queue_work(q,w) do { assert(locked && !(q)->pending); (q)->pending=(w); } while (0)
static void run_job(struct kthread_worker *worker)
{
    struct kthread_work *job=worker->pending;
    assert(!locked && job);
    worker->pending=NULL;
    job->run(job);
}
#define kthread_destroy_worker(q) do { if ((q)->pending) run_job(q); } while (0)
typedef unsigned int cpumask_t;
static unsigned int frequencies[]={1600,2400,3200,3200};
static cpumask_t mask=15, active=15;
static struct { cpumask_t *cpus_ptr; int policy; } task={&mask,0};
#define current (&task)
#define cpu_active_mask (&active)
#define cpumask_copy(dst,src) (*(dst)=*(src))
static cpumask_t permitted=15, shrink_to;
#define cpuset_cpus_allowed(t,dst) (*(dst)=permitted)
#define cpumask_equal(a,b) (*(a)==*(b))
#define cpumask_subset(a,b) (!(*(a)&~*(b)))
#define cpumask_and(dst,a,b) (*(dst)=*(a)&*(b))
#define cpumask_clear_cpu(i,m) (*(m)&=~(1u<<(i)))
#define cpumask_empty(m) (!*(m))
#define for_each_cpu(i,m) for ((i)=0; (i)<4; ++(i)) if (*(m)&(1u<<(i)))
#define cpufreq_get_hw_max_freq(i) frequencies[i]
static int set_cpus_allowed_ptr(void *task, cpumask_t *target)
{
    mask=*target;
    if (shrink_to) {
        permitted=shrink_to;
        shrink_to=0;
    }
    return 0;
}
#define SCHED_NORMAL 0
#define SCHED_FIFO 1
struct sched_param { int sched_priority; };
#define sched_setscheduler_nocheck(t,p,x) (assert(!locked && (x)->sched_priority==(p)),task.policy=(p),0)
#define sched_set_normal(t,n) (task.policy=0)
static unsigned long jiffies;
#define time_after_eq(a,b) ((long)((a)-(b))>=0)
#define msecs_to_jiffies(n) (n)
/* FUNCTIONS */

static unsigned int shrink_page_list(struct list_head *list, pg_data_t *node,
                                     struct scan_control *sc, struct reclaim_stat *st,
                                     bool ignore, struct file_reclaim_ctx *retry, struct yudi_scan *scan)
{
    assert(!scan);
    assert(!locked && retry->worker && !ignore && sc->may_unmap);
    calls++;
    if (inject==2) {
        assert(task.policy==SCHED_FIFO && mask==3);
        async_dedicated=false;
        assert(file_reclaim_enqueue(node,&second,1));
        node->isolated++;
        assert(!mock_wq.pending && !mock_thread.pending);
        inject=0;
    }
    if (inject) {
        inject=0;
        assert(!file_reclaim_enqueue(node,&second,2));
        assert(file_reclaim_enqueue(node,&second,1));
        node->isolated++;
        list_del(list->next); /* the first batch was entirely reclaimed */
        return FILE_RECLAIM_LIMIT-1;
    }
    return 0; /* second attempt failed, worker must return this page */
}

static void test_protection(void)
{
    int ptl=1;
    pte_t table[512]={0};
    struct vm_area_struct vma={.vm_file=1,.vm_end=514UL<<12};
    struct page_vma_mapped_walk walk={.vma=&vma,.pte=&table[511],.pmd=1,
                                      .ptl=&ptl,.address=511UL<<12};
    struct yudi_scan scan;
    struct scan_control sc={.priority=DEF_PRIORITY,.gfp_mask=GFP_KERNEL,.may_unmap=1};
    struct page p={.mapped=1,.pfn=99,.maps=20};
    bool retry=false;

    assert(!yudi_scan_begin(&scan,&sc,true,32,false));
    look_protect=true;
    assert(!yudi_scan_begin(&scan,&sc,true,32,true));
    assert(!yudi_scan_begin(&scan,&sc,false,32,false));
    assert(!yudi_scan_begin(&scan,&sc,true,19,false));
    kswapd=0; assert(!yudi_scan_begin(&scan,&sc,true,32,false)); kswapd=1;
    available=100; assert(!yudi_scan_begin(&scan,&sc,true,32,false)); available=101;
    sc.target_mem_cgroup=1; assert(!yudi_scan_begin(&scan,&sc,true,32,false)); sc.target_mem_cgroup=0;
    sc.priority=1; assert(!yudi_scan_begin(&scan,&sc,true,32,false)); sc.priority=DEF_PRIORITY;
    vendor=14; assert(!yudi_scan_begin(&scan,&sc,true,32,false)); vendor=0;
    assert(yudi_scan_begin(&scan,&sc,true,32,false)==&scan && scan.budget==1);
    table[511]=2; table[510]=99*4+3; table[509]=2;
    vma.vm_flags=VM_SEQ_READ; yudi_look_fill(&walk,&scan.window); assert(!scan.window.nr);
    vma.vm_flags=0; vma.vm_start=510UL<<12;
    yudi_look_fill(&walk,&scan.window);
    assert(scan.window.nr==1 && table[510]==99*4+3);
    ptes=0;
    assert(page_check_references(&p,&sc,&retry,&scan)==PAGEREF_RECLAIM);
    assert(!scan.window.nr && scan.budget==1);
    yudi_look_fill(&walk,&scan.window);
    ptes=1;
    assert(page_check_references(&p,&sc,&retry,&scan)==PAGEREF_ACTIVATE);
    assert(!scan.budget && look_promoted==1 && look_matched==2);
    look_protect=false;
    mapped_protect=true;
    for (vendor=6; vendor<=13; vendor++) assert(!yudi_scan_begin(&scan,&sc,true,32,false));
    vendor=0;
    assert(yudi_scan_begin(&scan,&sc,true,40,false)==&scan);
    ptes=-1;
    assert(page_check_references(&p,&sc,&retry,&scan)==PAGEREF_KEEP && retry && p.referenced);
    ptes=0; retry=false;
    assert(page_check_references(&p,&sc,&retry,&scan)==PAGEREF_KEEP && !p.referenced);
    assert(page_check_references(&p,&sc,&retry,&scan)==PAGEREF_RECLAIM);
    ptes=1; p.maps=19;
    assert(page_check_references(&p,&sc,&retry,&scan)==PAGEREF_KEEP);
    p.referenced=0; p.anon=1; p.swap=1; p.maps=20;
    assert(page_check_references(&p,&sc,&retry,&scan)==PAGEREF_ACTIVATE);
    assert(!scan.budget && mapped_kept==1 && mapped_promoted==1);
    mapped_protect=false;
}

static void test_scheduling(void)
{
    pg_data_t node={.isolated=1,.inactive=8*FILE_RECLAIM_LIMIT};
    struct page p={.mapped=1};
    struct file_reclaim_queue *q=&file_queues[0];
    struct file_reclaim_sched state={};
    cpumask_t saved;
    unsigned long handled=q->handled;

    active=12; assert(!file_reclaim_affinity(&saved,&state.applied) && mask==15);
    active=15; frequencies[1]=0; assert(!file_reclaim_affinity(&saved,&state.applied));
    frequencies[1]=2400;
    shrink_to=1;
    assert(file_reclaim_affinity(&saved,&state.applied) && mask==1);
    state.affinity=true;
    file_reclaim_leave(&state);
    assert(mask==1 && !state.failed);
    mask=permitted=15;
    state=(struct file_reclaim_sched){};
    async_dedicated=async_avoid_high=async_fifo=true;
    file_reclaim_start(&node);
    file_reclaim_enter(q,&state,SWAP_CLUSTER_MAX+1);
    assert(!state.fifo && state.affinity);
    file_reclaim_leave(&state);
    assert(mask==15);
    state=(struct file_reclaim_sched){};
    file_reclaim_enter(q,&state,SWAP_CLUSTER_MAX+1);
    assert(state.affinity && mask==3);
    mask=2;
    file_reclaim_leave(&state);
    assert(mask==2);
    mask=15;
    second.returned=0;
    q->slab_busy=true;
    assert(!file_reclaim_enqueue(&node,&p,1));
    assert(!q->pending && !mock_thread.pending && !mock_wq.pending);
    q->slab_busy=false;
    assert(file_reclaim_enqueue(&node,&p,1));
    inject=2; run_job(&mock_thread);
    assert(!task.policy && mask==15 && p.returned && mock_wq.pending);
    assert(q->stats.dedicated_runs==1 && q->stats.fifo_runs==1 && q->stats.affinity_runs==1);
    drain(&mock_wq);
    assert(!node.isolated && second.returned==1 && q->handled==handled+2);
    async_dedicated=true;
    p.returned=0; node.isolated=1;
    assert(file_reclaim_enqueue(&node,&p,1));
    run_job(&mock_thread);
    assert(q->stats.fifo_skips==1 && !node.isolated);
    p.returned=0; node.isolated=1;
    assert(file_reclaim_enqueue(&node,&p,1));
    async_dedicated=false;
    run_job(&mock_thread);
    assert(q->stats.dedicated_runs==3 && q->stats.affinity_runs==2);
    assert(!task.policy && mask==15 && !node.isolated && p.returned==1);
    async_dedicated=true;
    p.returned=0; node.isolated=1;
    assert(file_reclaim_enqueue(&node,&p,1));
    file_reclaim_stop(0);
    assert(!node.isolated && p.returned==1 && !q->thread && !mock_thread.pending);
    fail_thread=1; file_reclaim_start(&node);
    p.returned=0; node.isolated=1;
    assert(file_reclaim_enqueue(&node,&p,1) && mock_wq.pending && q->stats.fallbacks==1);
    file_reclaim_stop(0);
    assert(!node.isolated && p.returned==1);
}

int main(void)
{
    pg_data_t node={0};
    struct file_reclaim_queue *q=&file_queues[0];
    struct page p={.mapped=1,.referenced=1};
    struct scan_control sc={.priority=1,.gfp_mask=GFP_KERNEL,.may_unmap=1};
    bool retry=false;
    assert(file_reclaim_allowed(&sc,true) && !file_reclaim_allowed(&sc,false));
    sc.priority=0; assert(!file_reclaim_allowed(&sc,true)); sc.priority=1;
    sc.target_mem_cgroup=1; assert(!file_reclaim_allowed(&sc,true)); sc.target_mem_cgroup=0;
    sc.gfp_mask=__GFP_IO; assert(!file_reclaim_allowed(&sc,true));
    sc.gfp_mask=__GFP_FS; assert(!file_reclaim_allowed(&sc,true));
    for (vendor=1; vendor<=5; vendor++) assert(!file_reclaim_enabled());
    vendor=0;
    assert(file_reclaim_candidate(&p));
    p.anon=1; assert(!file_reclaim_candidate(&p)); p.anon=0;
    p.dirty=1; assert(!file_reclaim_candidate(&p)); p.dirty=0;
    p.writeback=1; assert(!file_reclaim_candidate(&p)); p.writeback=0;
    ptes=-1;
    assert(page_check_references(&p,&sc,&retry,NULL)==PAGEREF_KEEP && retry && p.referenced);
    retry=false; ptes=1;
    assert(page_check_references(&p,&sc,&retry,NULL)==PAGEREF_ACTIVATE && !retry);
    assert(!file_reclaim_fits(0,0,0) && !file_reclaim_fits(0,0,~0UL));
    assert(file_reclaim_fits(3584,0,512) && !file_reclaim_fits(3585,0,512));
    fail_alloc=1; file_reclaim_start(&node);
    assert(!file_reclaim_enqueue(&node,&p,1));
    fail_alloc=0; file_reclaim_start(&node);
    /* The current batch is already in the isolated count. */
    node.inactive=8;
    node.isolated=2;
    assert(!file_reclaim_enqueue(&node,&p,1));
    node.isolated=1;
    assert(!file_reclaim_enqueue(&node,&p,2));
    assert(file_reclaim_headroom(&node,1) && !q->pending && !mock_wq.pending);
    node.inactive=8*FILE_RECLAIM_LIMIT;
    node.isolated=FILE_RECLAIM_LIMIT-1;
    assert(file_reclaim_enqueue(&node,&p,node.isolated));
    inject=1; drain(&mock_wq);
    assert(q->peak==FILE_RECLAIM_LIMIT && !q->busy && q->pending==1);
    assert(node.isolated==1 && !p.returned && q->reclaimed==FILE_RECLAIM_LIMIT-1);
    drain(&mock_wq);
    assert(!node.isolated && second.returned==1 && q->handled==FILE_RECLAIM_LIMIT);
    assert(!q->busy && !q->pending && !mock_wq.pending);
    node.isolated=1;
    assert(file_reclaim_enqueue(&node,&p,1));
    file_reclaim_stop(0);
    assert(!q->wq && !node.isolated && p.returned==1 && calls==2);
    assert(!file_reclaim_enqueue(&node,&p,1) && !locked);
    test_protection();
    test_scheduling();
    puts("file contention, queue limits, retry, return and node shutdown OK");
}
