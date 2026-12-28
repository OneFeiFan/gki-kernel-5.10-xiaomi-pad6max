/* Exercise the driver's classification and priority decision with fake tasks.
 * No scheduler calls or device I/O. Vendor words are sentinels, not a KMI mock.
 */
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint32_t u32;
typedef uint8_t u8;
typedef unsigned long long atomic64_t;
/* Match the kernel's one-argument static_assert under C11. */
#undef static_assert
#define static_assert(expr) _Static_assert((expr), #expr)
#define ATOMIC64_INIT(v) (v)
#define atomic64_inc(p) (++*(p))
#define BIT(i) (1U << (i))
#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
#define READ_ONCE(x) (x)
#define container_of(p,t,m) ((t *)((char *)(p)-offsetof(t,m)))
#define module_param_named(...)
#define MODULE_PARM_DESC(...)
#define TASK_COMM_LEN 16
#define TF_ONE_WAY 1
#define MAX_USER_RT_PRIO 100
#define NICE_TO_PRIO(n) (120+(n))
#define PRIO_TO_NICE(n) ((n)-120)
#define SCHED_NORMAL 0
#define SCHED_FIFO 1
#define SCHED_RR 2
#define SCHED_BATCH 3
#define SCHED_DEADLINE 6
#define str_has_prefix(s,k) (!strncmp((s),(k),strlen(k)))
struct task_struct {
    char comm[16];
    struct task_struct *group_leader;
    unsigned int policy;
    int normal_prio, pid, tgid, limit;
    bool cap, sched_reset_on_fork;
};
struct binder_priority { unsigned int sched_policy; int prio; };
struct binder_proc { struct task_struct *tsk; };
struct binder_thread;
struct binder_transaction {
    struct binder_transaction *from_parent;
    struct binder_thread *to_thread;
    struct binder_priority priority, saved_priority;
    bool need_reply, set_priority_called;
    unsigned int flags;
    uint64_t vendor[3];
};
struct binder_thread {
    struct binder_proc *proc;
    struct binder_transaction *transaction_stack;
};
static struct task_struct *current;
static bool skip_hook, refuse;
static unsigned int providers;
#define trace_android_vh_binder_proc_transaction_finish_enabled() (providers&1)
#define trace_android_vh_binder_set_priority_enabled() (providers&2)
#define trace_android_vh_binder_trans_enabled() (providers&4)
static int locked, sets;
#define binder_inner_proc_lock(p) do { assert(!locked); locked=1; } while (0)
#define binder_inner_proc_unlock(p) do { assert(locked); locked=0; } while (0)
#define task_rlimit(p,k) ((p)->limit)
#define has_capability_noaudit(p,k) ((p)->cap)
#define get_task_comm(buf,p) do { assert(!locked); memcpy((buf),(p)->comm,16); } while (0)
#define trace_android_vh_binder_priority_skip(p,s) (*(s)=skip_hook)
#define trace_android_vh_binder_set_priority(t,p) ((void)0)
static void binder_set_priority(struct task_struct *p, struct binder_priority d)
{
    sets++;
    if (!refuse) {
        if (p->policy != d.sched_policy)
            p->sched_reset_on_fork=true;
        p->policy=d.sched_policy;
        p->normal_prio=d.prio;
    }
}
static void binder_do_set_priority(struct task_struct *p, struct binder_priority d,
                                   bool verify, bool reset)
{
    assert(!verify);
    p->policy=d.sched_policy;
    p->normal_prio=d.prio;
    p->sched_reset_on_fork=reset;
}
static void binder_restore_priority(struct task_struct *p, struct binder_priority d)
{
    binder_do_set_priority(p,d,false,true);
}
/* FUNCTIONS */

static struct task_struct caller={.comm="com.miui.home",.pid=7,.tgid=7,.limit=1};
static struct task_struct server={.comm="surfaceflinger",.normal_prio=120,.limit=1};
static struct binder_proc proc={.tsk=&server};
static struct binder_thread thread={.proc=&proc};
static struct binder_priority normal={SCHED_NORMAL,120};
static const uint64_t sentinel[]={8000007,1000,1001};

static void prepare(struct yudi_binder_txn *x, struct yudi_binder_txn *parent)
{
    *x=(struct yudi_binder_txn){};
    current=&caller;
    x->txn.need_reply=true;
    x->txn.priority=normal;
    x->txn.to_thread=&thread;
    memcpy(x->txn.vendor,sentinel,sizeof(sentinel));
    yudi_classify(&x->txn,&proc,parent!=NULL);
    x->txn.from_parent=parent ? &parent->txn : NULL;
    yudi_link_parent(&x->txn);
    assert(!memcmp(x->txn.vendor,sentinel,sizeof(sentinel)));
    current=&server;
    thread.transaction_stack=&x->txn;
}

int main(void)
{
    struct yudi_binder_txn x,parent;
    bool prefix;
    caller.group_leader=&caller;
    assert(yudi_task_tag("xcom.miui.home",&prefix)==1 && !prefix);
    assert(yudi_task_tag("ndroid.systemui",&prefix)==2 && prefix);
    assert(yudi_task_tag("surfaceflinger",&prefix)==4);
    assert(yudi_task_tag("cameraserver",&prefix)==8);
    assert(yudi_task_tag("ngdong.app.mall",&prefix)==BIT(28));
    assert(yudi_named_rt("com.miui.home","RenderThread",true,false));
    assert(!yudi_named_rt("com.miui.home","RenderThread",false,false));
    assert(yudi_named_rt("surfaceflinger","passBlur",false,false));
    assert(yudi_named_rt("cameraserver","C3Dev-0-ReqQ",false,false));
    assert(!yudi_named_rt("cameraserver","C3Dev-0",false,false));
    assert(yudi_named_rt("ndroid.systemui","wmshell.main",false,false));
    assert(yudi_named_rt("ndroid.systemui","ll.splashscreen",false,false));
    assert(yudi_named_rt("ndroid.systemui","allocateBuffers",false,false));
    assert(yudi_named_rt("app","app",false,true));
    prepare(&x,NULL);
    binder_transaction_priority(&server,&x.txn,normal,true);
    binder_transaction_priority(&server,&x.txn,normal,true);
    assert(sets==1 && yudi_should_boost(&x));
    /* A partial set (e.g. WALT plus binder_gki) must not suppress us. */
    for (providers=0;providers<7;providers++)
        assert(yudi_sched_active() && yudi_should_boost(&x));
    assert(!yudi_sched_active() && !yudi_should_boost(&x));
    yudi_delivered(&thread); /* another provider registered after the read */
    assert(sets==1 && !x.boosted);
    providers=0;
    assert(!x.surface && x.tag==1 && x.txn.saved_priority.prio==120);
    yudi_delivered(&thread);
    assert(x.boosted && server.policy==SCHED_FIFO && server.normal_prio==98);
    assert(sets==2 && yudi_boosts==1 && !locked);
    assert(x.txn.saved_priority.prio==120 && !memcmp(x.txn.vendor,sentinel,sizeof(sentinel)));
    assert(server.sched_reset_on_fork && !x.reset_on_fork);
    struct binder_transaction nested={.from_parent=&x.txn,.priority={SCHED_FIFO,98}};
    yudi_sched=false;
    yudi_native_priority(&nested);
    assert(nested.priority.sched_policy==SCHED_NORMAL && nested.priority.prio==120);
    nested.priority=(struct binder_priority){SCHED_FIFO,97};
    yudi_native_priority(&nested);
    assert(nested.priority.prio==97);
    yudi_restore_reply(&x.txn);
    assert(server.policy==SCHED_NORMAL && !server.sched_reset_on_fork);
    yudi_sched=true;
    parent=x;
    server.policy=SCHED_NORMAL; server.normal_prio=120;
    parent.tag=2;
    prepare(&x,&parent);
    assert(x.tag==2 && x.surface && x.origin_rt);
    assert(!memcmp(parent.txn.vendor,sentinel,sizeof(sentinel)));
    parent.tag=0;
    prepare(&x,&parent);
    assert(!x.tag && x.surface);
    parent.txn.flags=TF_ONE_WAY;
    prepare(&x,&parent);
    assert(!x.surface);
    strcpy(server.comm,"other");
    parent.tag=1; parent.inherit_rt=false;
    prepare(&x,&parent);
    x.inherit_rt=true;
    assert(x.tag==1 && !x.origin_rt && !yudi_should_boost(&x));
    strcpy(caller.comm,"unlisted");
    prepare(&x,NULL);
    x.inherit_rt=true;
    assert(!x.tag && !yudi_should_boost(&x)); /* nonzero vendor timestamp low bits */
    strcpy(caller.comm,"com.miui.home");
    caller.limit=0;
    prepare(&x,NULL);
    x.inherit_rt=true;
    assert(x.tag==1 && !yudi_should_boost(&x));
    caller.limit=1;
    prepare(&x,NULL);
    skip_hook=true;
    binder_transaction_priority(&server,&x.txn,normal,true);
    assert(!x.inherit_rt && !yudi_should_boost(&x));
    skip_hook=false;
    prepare(&x,NULL);
    binder_transaction_priority(&server,&x.txn,normal,false);
    assert(!yudi_should_boost(&x));
    prepare(&x,NULL);
    binder_transaction_priority(&server,&x.txn,normal,true);
    assert(yudi_should_boost(&x));
    sets=0;
    yudi_sched=false;
    assert(!yudi_should_boost(&x));
    yudi_delivered(&thread);
    yudi_sched=true;
    server.limit=0;
    yudi_delivered(&thread);
    server.limit=1;
    x.txn.flags=TF_ONE_WAY;
    yudi_delivered(&thread);
    x.txn.flags=0;
    server.policy=SCHED_RR; server.normal_prio=87;
    yudi_delivered(&thread);
    server.policy=SCHED_FIFO; server.normal_prio=95;
    yudi_delivered(&thread);
    server.policy=SCHED_DEADLINE;
    yudi_delivered(&thread);
    assert(!sets && !x.boosted);
    server.policy=SCHED_NORMAL; server.normal_prio=120;
    refuse=true;
    yudi_delivered(&thread);
    assert(sets==1 && !x.boosted && yudi_boosts==1);
    refuse=false;
    server.policy=SCHED_RR; server.normal_prio=98;
    yudi_delivered(&thread);
    assert(sets==2 && x.boosted && yudi_boosts==2 && yudi_fifo_one(&server));
    assert(!locked && !memcmp(x.txn.vendor,sentinel,sizeof(sentinel)));
    x.reset_on_fork=true;
    yudi_restore_reply(&x.txn);
    assert(server.sched_reset_on_fork);
    puts("Binder classification, nested tags, vendor isolation, vetoes and FIFO floor OK");
}
