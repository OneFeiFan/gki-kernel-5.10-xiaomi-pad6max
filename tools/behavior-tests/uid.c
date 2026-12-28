/* Synthetic tasks. Invoke the real UID notifier between a live scan and commit. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>

typedef uint64_t u64;
typedef int64_t s64;
struct task_io_accounting {
    u64 read_bytes, write_bytes, cancelled_write_bytes, rchar, wchar, syscfs;
};
struct task_struct {
    struct task_io_accounting ioac;
    u64 utime, stime;
    uid_t uid;
    bool accounted;
};
struct notifier_block { int unused; };
struct hlist_node { int unused; };
static struct task_struct tasks[3];
static int held, walking, registration_fails, walks;
static struct task_struct *racing;
static void finish_walk(void);
#define NOTIFY_OK 0
#define READ_ONCE(v) (v)
#define pr_err_ratelimited(...)
#define task_uid(t) ((t)->uid)
#define from_kuid_munged(ns,k) (k)
#define task_uid_accounted(t) ((t)->accounted)
#define task_set_uid_accounted(t) ((t)->accounted = true)
#define for_each_process_thread(p,t) for ((t) = tasks; (t) < tasks + 3; (t)++)
#define rcu_read_lock() do { assert(!walking); walking=1; walks++; } while (0)
#define rcu_read_unlock() finish_walk()
#define task_cputime_adjusted(t,u,s) do { *(u)=(t)->utime; *(s)=(t)->stime; } while (0)
static void lock_uid(uid_t uid) { assert(!walking && !held); held=1; }
static void unlock_uid(uid_t uid) { assert(!walking && held); held=0; }
/* TYPES */
static struct uid_entry entry, extra;
static int uid_discovery_lock, nr_threads = 3, registrations, fail_alloc;
#define mutex_lock(m) do { assert(!walking && !*(m)); *(m) = 1; } while (0)
#define mutex_unlock(m) do { assert(!walking && *(m)); *(m) = 0; } while (0)
#define max(a,b) ((a) > (b) ? (a) : (b))
#define kvmalloc_array(n,w,g) (fail_alloc ? NULL : calloc(n,w))
#define kvfree(p) free(p)
#define sort(p,n,w,cmp,swap) qsort(p,n,w,cmp)
static struct uid_entry *find_or_register_uid(uid_t uid)
{
    assert(held && !walking);
    if (registration_fails)
        return NULL;
    registrations++;
    if (uid == entry.uid)
        return &entry;
    assert(uid_discovery_lock && uid == tasks[2].uid);
    extra.uid = uid;
    return &extra;
}
/* FUNCTIONS */

static void finish_walk(void)
{
    assert(walking);
    walking = 0;
    if (racing) {
        struct task_struct *target = racing;
        assert(!held);
        racing = NULL;
        process_notifier(NULL, 0, target);
    }
}

int main(void)
{
    struct uid_sample sample;
    struct task_struct *a = &tasks[0], *b = &tasks[1];

    entry.uid = a->uid = b->uid = 10001;
    tasks[2].uid = 10002;
    tasks[2].utime = 200;
    a->utime = 9;
    b->utime = 2;
    a->stime = 7;
    a->ioac.read_bytes = 64;
    b->ioac.read_bytes = 16;
    a->ioac.write_bytes = 48;
    a->ioac.cancelled_write_bytes = 12;
    a->ioac.syscfs = 1;

    fail_alloc = 1;
    assert(discover_live_uids() == -ENOMEM && !uid_discovery_lock);
    fail_alloc = 0;
    registration_fails = 1;
    assert(discover_live_uids() == -ENOMEM && !uid_discovery_lock && !held);
    process_notifier(NULL, 0, a);
    assert(!held && !a->accounted && !entry.exit_seq);
    registration_fails = 0;
    assert(!discover_live_uids() && registrations == 2 && extra.uid == 10002);
    assert(!uid_discovery_lock && !held && !walking);
    lock_uid(extra.uid);
    sample_live_tasks(&extra, &sample, true);
    assert(sample.utime == 200 && !extra.exit_seq);
    unlock_uid(extra.uid);

    lock_uid(entry.uid);
    update_io_stats_uid(&entry);
    assert(entry.io[0].read_bytes == 80 && entry.io[0].write_bytes == 36);
    walks = 0;
    racing = a;
    sample_live_tasks(&entry, &sample, true);
    assert(walks == 2 && held && entry.exit_seq == 1);
    assert(sample.utime + entry.utime == 11 && entry.stime == 7);
    /* The task remains visible while already accounted, as during ptrace. */
    update_io_stats_uid(&entry);
    assert(entry.io[0].read_bytes == 80 && entry.io[0].fsync == 1);
    entry.state = UID_STATE_BACKGROUND;
    b->ioac.read_bytes += 8;
    walks = 0;
    racing = b;
    update_io_stats_uid(&entry);
    assert(walks == 2 && held && entry.exit_seq == 2);
    assert(entry.io[1].read_bytes == 8 && entry.io[0].read_bytes == 80);
    update_io_stats_uid(&entry);
    assert(entry.io[1].read_bytes == 8 && entry.utime == 11);
    unlock_uid(entry.uid);

    registrations = 0;
    assert(!discover_live_uids() && registrations == 1);
    /* Recreate the UID while both old tasks are still visible. */
    entry = (struct uid_entry){.uid = a->uid};
    process_notifier(NULL, 0, a);
    lock_uid(entry.uid);
    sample_live_tasks(&entry, &sample, true);
    update_io_stats_uid(&entry);
    assert(!entry.exit_seq && !entry.utime && !sample.utime && !entry.io[0].read_bytes);
    unlock_uid(entry.uid);
    puts("UID live/exit handoff, bounded retry, IO state and UID reuse OK");
}
