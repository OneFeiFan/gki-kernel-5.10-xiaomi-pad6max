/* Observe timer cleanup and the ordering of CSS release and quota accounting. */
#include <stdbool.h>
#include <assert.h>
#include <stddef.h>

struct cfs_bandwidth_state {
    struct { void *next; } throttled_cfs_rq;
    int period_timer, slack_timer, quota;
};
#define hrtimer_cancel(timer) (++*(timer))
#define RUNTIME_INF (-1)
struct task_group { struct cfs_bandwidth_state bw; };
struct cgroup_subsys_state { struct task_group tg; };
static int locked, notified, freed, hotplug, decrements;
#define css_tg(css) (&(css)->tg)
#define tg_cfs_bandwidth(tg) (&(tg)->bw)
#define raw_spin_lock_irq(p) do { assert(!locked); locked=1; } while (0)
#define raw_spin_unlock_irq(p) do { assert(locked); locked=0; } while (0)
#define trace_android_vh_cpu_cgroup_css_free(css) do { assert(!freed); notified=1; } while (0)
#define sched_free_group(tg) do { assert(!locked && notified); freed=1; } while (0)
#define cpus_read_lock() do { assert(freed); hotplug=1; } while (0)
#define cfs_bandwidth_usage_dec() do { assert(hotplug); decrements++; } while (0)
#define cpus_read_unlock() do { assert(hotplug); hotplug=0; } while (0)
/* FUNCTIONS */

int main(void)
{
    struct cfs_bandwidth_state group = {0};
    struct cgroup_subsys_state css = {0};
    css.tg.bw.quota = RUNTIME_INF;
    cpu_cgroup_css_free(&css);
    assert(freed && !decrements && !hotplug);
    freed = notified = 0;
    css.tg.bw.quota = 300;
    cpu_cgroup_css_free(&css);
    assert(freed && decrements == 1 && !hotplug);
    destroy_cfs_bandwidth(NULL);
    destroy_cfs_bandwidth(&group);
    assert(!group.period_timer && !group.slack_timer);
    group.throttled_cfs_rq.next = &group;
    destroy_cfs_bandwidth(&group);
    assert(group.period_timer == 1 && group.slack_timer == 1);
}
