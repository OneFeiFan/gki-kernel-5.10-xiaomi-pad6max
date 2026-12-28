/* Single memcg. Run real LRU selection and capture the targets before IO. */
#include <assert.h>
#include <stdio.h>
#include <stdbool.h>
#include <stdint.h>
typedef uint8_t u8;
typedef uint64_t u64;
#define likely(x) (x)
#define unlikely(x) (x)
#define __read_mostly
struct sysinfo { unsigned long totalram; };
static void si_meminfo(struct sysinfo *s) { s->totalram = 10000; }
enum { NR_ACTIVE_ANON, NR_INACTIVE_ANON, NR_ISOLATED_ANON, NR_ACTIVE_FILE,
       NR_INACTIVE_FILE, NR_ISOLATED_FILE, NR_FILE_DIRTY };
typedef struct { int node_id; unsigned long pages[7]; } pg_data_t;
#define node_page_state(p,n) ((p)->pages[n])
struct mem_cgroup { long swap; int frozen, low; unsigned long minimum; };
struct scan_control {
    struct mem_cgroup *target_mem_cgroup;
    int may_swap, anon_below_min, clean_below_min, clean_below_low,
        memcg_low_reclaim, memcg_low_skipped, priority, file_is_tiny, cache_trim_mode;
    unsigned long nr_reclaimed, nr_scanned, nr_to_reclaim, anon_cost, file_cost;
};
enum lru_list { INACTIVE_ANON, ACTIVE_ANON, INACTIVE_FILE, ACTIVE_FILE, NR_LRU_LISTS };
struct lruvec { struct mem_cgroup *memcg; };
struct blk_plug { int unused; };
#define for_each_evictable_lru(i) for ((i)=0;(i)<NR_LRU_LISTS;(i)++)
#define is_file_lru(i) ((i) >= INACTIVE_FILE)
#define READ_ONCE(x) (x)
#define LRU_ACTIVE_ANON ACTIVE_ANON
static unsigned long sizes[] = {128, 128, 128, 128};
#define lruvec_lru_size(l,i,x) sizes[i]
#define lruvec_memcg(l) ((l)->memcg)
#define mem_cgroup_swappiness(m) 100
#define mem_cgroup_get_nr_swap_pages(m) ((m)->swap)
#define mem_cgroup_iter(m,prev,a) ((prev)?NULL:(m))
#define mem_cgroup_lruvec(m,p) (&(struct lruvec){(m)})
#define mem_cgroup_protection(t,m,p,q) do { *(p)=(m)->minimum; *(q)=0; } while (0)
#define mem_cgroup_size(m) 1023UL
#define mem_cgroup_online(m) true
#define cgroup_reclaim(s) true
#define ANON_AND_FILE 2
#define SWAP_CLUSTER_MAX 32UL
#define max(a,b) ((a)>(b)?(a):(b))
#define min(a,b) ((a)<(b)?(a):(b))
#define div64_u64(a,b) ((a)/(b))
#define DIV64_U64_ROUND_UP(a,b) (((a)+(b)-1)/(b))
#define BUG() assert(0)
#define cond_resched()
#define trace_android_vh_shrink_node_memcgs(m,s)
#define trace_android_vh_tune_swappiness(p)
#define trace_android_vh_tune_scan_type(p)
#define trace_android_rvh_set_balance_anon_file_reclaim(p)
#define mem_cgroup_calculate_protection(m,t)
#define mem_cgroup_below_min(m) ((m)->frozen)
#define mem_cgroup_below_low(m) ((m)->low)
#define memcg_memory_event(m,s)
#define vmpressure(...)
/* This fixture always uses targeted memcg reclaim. See async-slab.c for global. */
#define yudi_defer_slab(...) false
#define shrink_slab(...) slab++
static int lru, slab, anon, file, protected;
static void observe_scan(struct scan_control *sc, unsigned long *nr)
{
    lru++;
    anon = nr[0]+nr[1];
    file = nr[2]+nr[3];
    protected = sc->clean_below_min;
}
/* FUNCTIONS */

int main(void)
{
    pg_data_t node = {0};
    struct mem_cgroup m = {0};
    struct scan_control sc = {.target_mem_cgroup=&m, .priority=0};
    int cases[][4] = {{1,1499,1,0}, {1,1499,0,64}, {1,1499,1,64},
                      {1,1500,1,0}, {0,1499,1,0}};
    puts("enabled clean may_swap swap floor lru slab anon_scan file_scan");
    for (unsigned n=0; n<sizeof cases/sizeof *cases; n++) {
        int *v = cases[n];
        sysctl_workingset_protection = v[0];
        node.pages[NR_INACTIVE_FILE] = v[1];
        node.pages[NR_ACTIVE_ANON] = 7000;
        sc.may_swap = v[2];
        m.swap = v[3];
        lru = slab = 0;
        prepare_workingset_protection(&node, &sc);
        shrink_node_memcgs(&node, &sc);
        printf("%d %d %d %d %d %d %d %d %d\n", v[0],v[1],v[2],v[3],
               sc.clean_below_min, lru, slab, anon, file);
        assert(sc.clean_below_min == (n < 3));
        assert(lru == 1 && slab == 1);
        assert(protected == (n == 2));
        assert(anon == (n == 2 ? 256 : 0) && file == (n == 2 ? 0 : 256));
    }
    lru = slab = 0;
    sc.clean_below_min = sc.anon_below_min = sc.clean_below_low = 1;
    m.frozen = 1;
    shrink_node_memcgs(&node, &sc);
    assert(!lru && !slab);
    m.frozen = 0;
    m.low = 1;
    shrink_node_memcgs(&node, &sc);
    assert(!lru && !slab && sc.memcg_low_skipped);
    m.minimum = 512;
    sc.memcg_low_reclaim = 1;
    shrink_node_memcgs(&node, &sc);
    assert(lru == 1 && slab == 1 && !protected && !anon && file == 128);
    assert(sc.clean_below_min && sc.anon_below_min && sc.clean_below_low);
    /* Changing a ratio must take effect with the same total memory. */
    sysctl_workingset_protection = 1;
    sysctl_clean_min_ratio = 14;
    prepare_workingset_protection(&node, &sc);
    assert(!sc.clean_below_min);
    sysctl_clean_min_ratio = 15;
    prepare_workingset_protection(&node, &sc);
    assert(sc.clean_below_min && !sc.anon_below_min);

    /* Active anon alone cannot start the shrink loop. A nonzero protection
     * floor can also give an empty inactive anon list a nonzero target. */
    m.low = 0;
    m.swap = 64;
    sizes[INACTIVE_ANON] = 0;
    for (m.minimum = 0; m.minimum <= 512; m.minimum += 512) {
        lru = slab = 0;
        shrink_node_memcgs(&node, &sc);
        assert(lru == 1 && slab == 1 && file > 0 && !protected);
        assert(sc.clean_below_min);
    }
}
