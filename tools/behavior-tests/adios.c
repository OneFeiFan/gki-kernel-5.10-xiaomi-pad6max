/* Non-flush requests, an empty deadline tree and a fixed predictor. */
#include <string.h>
#include <stdio.h>
#include <assert.h>
#define RQF_DONTPREP 2
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
typedef uint64_t u64, sector_t, atomic64_t;
typedef int64_t s64;
typedef uint8_t u8;
typedef uint32_t u32;
struct request;
struct elevator_type {struct {void (*requeue_request)(struct request *);} ops;};
struct elevator_queue {struct elevator_type *type; void *elevator_data;};
struct request_queue {struct elevator_queue *elevator; struct request *last_merge;};
struct blk_mq_hw_ctx {struct request_queue *queue;};
struct list_head { int count; };
struct rb_node { struct rb_node *rb_left, *rb_right; };
struct rb_root_cached { struct { struct rb_node *rb_node; } rb_root; };
struct dl_group {struct rb_node node; u64 deadline; struct list_head rqs;};
struct adios_rq_data {
    int managed;
    u32 block_size;
    u64 pred_lat,deadline;
    struct request *rq;
    struct list_head *dl_group,dl_node;
};
struct request {
    struct request_queue *q;
    struct adios_rq_data rd;
    struct {struct adios_rq_data *priv[1];} elv;
    struct list_head queuelist;
    int rq_flags,cmd_flags;
    u64 io_start_time_ns,start_time_ns;
};
enum elv_merge { ELEVATOR_BACK_MERGE };
static struct dl_group group;
static int hashed,fail_group,allocations;
static struct adios_rq_data *reserve;
#define RQF_ELVPRIV 1
#define REQ_SYNC 256
#define REQ_OP_MASK 255
#define REQ_OP_FLUSH 2
#define ADIOS_QUANTUM_SHIFT 4
#define atomic64_add(v,p) (*(p)+=(v))
#define atomic64_sub_return(v,p) (*(p)-=(v))
#define set_adios_state(...)
#define eval_adios_state(a,b) ((a)->barrier)
#define scoped_guard(...) if(1)
#define list_empty(l) (!(l)->count)
#define list_add_tail(n,h) (++(h)->count)
#define INIT_LIST_HEAD(l) ((l)->count=0)
#define RB_EMPTY_ROOT(p) (!(p)->rb_node)
#define rb_entry(p,t,f) ((t *)(p))
#define rb_entry_safe(p,t,f) ((t *)(p))
#define rb_link_node(n,p,l) (*(l)=(n))
#define rb_insert_color_cached(...)
#define mempool_alloc(...) reserve
#define kmem_cache_zalloc(...) (++allocations,fail_group ? NULL : &group)
#define compliant(...) true
#define blk_mq_sched_try_insert_merge(...) false
#define adios_optype_not_read(r) false
#define rq_mergeable(r) true
#define elv_rqhash_add(q,r) (++hashed)
#define blk_rq_bytes(r) 4096
#define latency_model_predict(m,s) 1234
#define adios_optype(rq) ADIOS_READ
#define unlikely(x) (x)
#define rcu_read_lock()
#define rcu_read_unlock()
#define rcu_dereference(p) (p)
#define this_cpu_ptr(p) (p)
#define local_irq_save(f)
#define local_irq_restore(f)
#define blk_rq_pos(rq) 0
#define blk_rq_sectors(rq) 8
#define abs(x) llabs(x)
#define latency_model_input(...)
#define timer_reduce(...)
/* TYPES */
struct model {int base;};
struct adios_data {union adios_in_flight_rqs in_flight_rqs;
    u64 lat_model_latency_limit, latency_target[4];
    struct list_head prio_queue[2],barrier_queue;
    struct rb_root_cached dl_tree[2];
    bool barrier;
    struct { struct model *params; } latency_model[4];
    bool models_stable,is_rotational;
    struct adios_pcpu_completion *pcpu_completion;
};
/* FUNCTIONS */
int main(void){
    struct model m={0};
    struct adios_pcpu_completion pc={0};
    struct adios_data ad={.lat_model_latency_limit=50000,.pcpu_completion=&pc};
    ad.latency_model[0].params=ad.latency_model[1].params=&m;
    struct elevator_type ops={.ops.requeue_request=adios_requeue_request};
    struct elevator_queue e={&ops,&ad};
    struct request_queue q={&e};
    struct blk_mq_hw_ctx hctx={&q};
    struct request flush={.q=&q};
    flush.elv.priv[0]=&flush.rd;
    flush.rd.managed=true;
    assert(!get_rq_data(&flush));
    adios_completed_request(&flush,100);
    assert(flush.rd.managed && !ad.in_flight_rqs.scalar && !pc.last_completed_time);
    for(int reinsert=0;reinsert<3;reinsert++){
        ad.in_flight_rqs.scalar=0;
        struct request rq={.q=&q,.rq_flags=RQF_ELVPRIV,.io_start_time_ns=10};
        reserve=&rq.rd;
        adios_prepare_request(&rq);
        insert_request_pre_stability(&hctx,&rq,false);
        if(reinsert){
            if(reinsert==2) rq.rq_flags|=RQF_DONTPREP;
            blk_mq_sched_requeue_request(&rq);
            assert(ad.in_flight_rqs.count==(reinsert==2));
            if(reinsert==1) insert_request_pre_stability(&hctx,&rq,true);
        }
        assert(ad.in_flight_rqs.count==1 && ad.in_flight_rqs.total_pred_lat==1234);
        adios_completed_request(&rq,100);
        assert(!ad.in_flight_rqs.scalar && !rq.rd.managed);
        printf("reinsert=%d after_one_completion count=%u predicted=%llu\n",
            reinsert,(unsigned)ad.in_flight_rqs.count,
            (unsigned long long)ad.in_flight_rqs.total_pred_lat);
    }
    struct request rq={.q=&q,.rq_flags=RQF_ELVPRIV,.io_start_time_ns=10};
    rq.elv.priv[0]=&rq.rd;
    reserve=NULL;
    adios_prepare_request(&rq);
    assert(!get_rq_data(&rq));
    ad.prio_queue[1].count=0;
    insert_request_pre_stability(&hctx,&rq,false);
    assert(ad.prio_queue[1].count==1 && !ad.in_flight_rqs.scalar);
    adios_completed_request(&rq,100);
    ad.prio_queue[1].count=0;
    ad.barrier=true;
    insert_request_post_stability(&hctx,&rq,false);
    assert(ad.barrier_queue.count==1 && !ad.prio_queue[1].count);
    ad.barrier=false;
    ad.barrier_queue.count=0;
    merge_or_insert_to_dl_tree(&ad,&rq,&q); /* released behind a barrier */
    assert(ad.prio_queue[1].count==1 && !ad.in_flight_rqs.scalar && !hashed);
    adios_completed_request(&rq,100);
    ad.prio_queue[1].count=0;
    reserve=&rq.rd;
    adios_prepare_request(&rq);
    fail_group=1;
    insert_request_post_stability(&hctx,&rq,false);
    assert(allocations==1 && !hashed && !q.last_merge && !rq.rd.dl_group);
    assert(ad.prio_queue[1].count==1 && ad.in_flight_rqs.count==1);
    adios_completed_request(&rq,100);
    assert(!ad.in_flight_rqs.scalar && !rq.rd.managed);
    ad.prio_queue[1].count=0;
    fail_group=0;
    adios_prepare_request(&rq);
    insert_request_post_stability(&hctx,&rq,false);
    assert(allocations==2 && hashed==1 && q.last_merge==&rq);
    assert(rq.rd.dl_group==&group.rqs && group.rqs.count==1 && !ad.prio_queue[1].count);
    fail_group=1;
    adios_request_merged(&q,&rq,ELEVATOR_BACK_MERGE);
    assert(allocations==2 && rq.rd.dl_group==&group.rqs && rq.rd.block_size==4096);
    puts("ADIOS missing metadata, fallback, barrier and merge ownership OK");
}
