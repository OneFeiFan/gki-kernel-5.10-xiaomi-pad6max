/* Synthetic files and buffers. No real device, paths or credentials. */
#include <assert.h>
#include <ctype.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <time.h>
#undef static_assert
#define static_assert(x) _Static_assert(x, #x)
typedef int64_t s64;
typedef uint64_t u64;
typedef uint32_t u32;
typedef unsigned long pgoff_t;
struct inode { int i_mode, i_uid; struct timespec stamp; u64 i_ino; };
struct dentry { struct { int len; } d_name; };
struct file { struct { struct dentry *dentry; } f_path; struct inode inode; };
static char *apk_path = "/data/app/~~id==/x.test-rand==/base.apk";
static int current, client = 1000;
static unsigned long jiffies = 1;
static long available = 1000000;
#define SZ_1M (1UL << 20)
#define SZ_64M (64UL << 20)
#define SZ_256M (256UL << 20)
#define PAGE_SHIFT 12
#define PAGE_SIZE 4096
#define HZ 250
#define PID_MAX_LIMIT 4194304
#define ARRAY_SIZE(a) (sizeof(a)/sizeof(*(a)))
#define DEFINE_SPINLOCK(x) int x
#define spin_lock(x)
#define spin_unlock(x)
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x,v) ((x) = (v))
#define time_before(a,b) ((long)((a)-(b)) < 0)
#define time_after_eq(a,b) ((long)((a)-(b)) >= 0)
#define i_mtime stamp
#define file_inode(f) (&(f)->inode)
#define d_absolute_path(...) apk_path
#define i_size_read(i) SZ_64M
#define IS_ERR(x) false
#define __kuid_val(x) (x)
#define uid_eq(a,b) ((a) == (b))
#define GLOBAL_ROOT_UID 0
#define current_uid() 10321
#define current_euid() client
#define task_pid_nr(t) (t)
#define task_tgid_nr(t) (t)
#define DIV_ROUND_UP_ULL(a,b) (((a)+(b)-1)/(b))
#define min_t(t,a,b) ((t)(a)<(t)(b)?(t)(a):(t)(b))
#define BIT_ULL(n) (1ULL << (n))
#define strscpy(d,s,n) snprintf(d,n,"%s",s)
#define __user
#define si_mem_available() available
#define copy_from_user(d,s,n) (memcpy(d,s,n),0)
#define copy_to_user(d,s,n) (memcpy(d,s,n),0)
#define get_user(x,p) ((x) = *(p),0)
#define put_user(x,p) (*(p) = (x),0)
#define kmalloc(n,f) malloc(n)
#define kfree(p) free(p)
/* FUNCTIONS */

int main(void)
{
    struct dentry d = {{8}};
    struct file f = {{&d}, {S_IFREG | 0644, 1000, {10, 20}, 99}};
    struct launch_reply arg = {.key = {10321, 123, "x.test"}};
#define send(c) launch_ioctl(NULL,c,(unsigned long)&arg)
    assert(LB_COLLECT == 0xc1084c01U && LB_CLEAR == 0xc1084c03U);
    assert(LB_STOP == 0xc1084c05U && LB_SIZE == 0xc1084c07U && LB_INFO == 0xc1084c08U);
    assert(send(LB_COLLECT) == -ENODEV);
    enabled = true;
    client = 10321;
    assert(send(LB_COLLECT) == -EACCES);
    client = 1000;
    assert(send(0xc1084c10U) == -ENOTTY);
    assert(!launch_path("/data/app/x.testx-id/base.apk", "x.test"));
    assert(!launch_path("/data/app/x.test-id/extra/base.apk", "x.test"));
    assert(!launch_path("/data/user/0/x.test/base.apk", "x.test"));
    assert(!send(LB_COLLECT));
    current = 124;
    launch_observe(&f, 63, 2);
    assert(!learned);
    arg.key.tid = 124;
    assert(!send(LB_COLLECT));
    launch_observe(&f, 63, 2);
    launch_observe(&f, 64, 1);
    launch_observe(&f, 0, 1);
    assert(learned == 2 && stats.starts == 1);
    for (int i = 128; i < 600; i += 32)
        launch_observe(&f, i, 100000);
    assert(learned == 256);
    assert(!send(LB_STOP) && !stats.saved && stats.staged == 1);
    assert(!send(LB_SIZE) && !arg.result);
    assert(!send(LB_COLLECT));
    launch_observe(&f, 62, 3);
    assert(!send(LB_STOP) && stats.saved == 1);
    assert(!send(LB_COLLECT));
    launch_observe(&f, 99, 1);
    assert(!send(LB_STOP) && stats.saved == 1);
    arg.key.tid = UINT32_MAX;
    assert(!send(LB_SIZE) && arg.result == 2624);
    arg.capacity = 2623;
    assert(send(LB_INFO) == -ENOSPC);
    arg.capacity++;
    assert(!send(LB_INFO) && arg.result == 1);
    assert(arg.apk.bitmap[0] == (1ULL << 63) && arg.apk.bitmap[1] == 1);
    assert(!arg.apk.bitmap[2]);
    assert(arg.apk.ino == 99 && arg.apk.sec == 10 && arg.apk.words == 256);
    assert(!strcmp(arg.apk.path, apk_path));
    available = 0;
    assert(!send(LB_SIZE) && !arg.result && stats.pressure == 1);
    available = 1000000;
    assert(!send(LB_SIZE) && arg.result);
    assert(!send(LB_CLEAR) && !send(LB_INFO) && !arg.result);
    arg.key.tid = 124;
    assert(!send(LB_COLLECT));
    launch_observe(&f, 1, 1);
    jiffies += 3 * HZ;
    assert(!send(LB_STOP) && stats.expired == 1 && stats.saved == 1);
    assert(!send(LB_COLLECT));
    launch_observe(&f, 10, 1);
    assert(!send(LB_STOP) && lookup_app(trials, &arg.key));
    assert(!send(LB_CLEAR) && !lookup_app(trials, &arg.key));
    for (int i = 0; i < 2; i++) {
        assert(!send(LB_COLLECT));
        launch_observe(&f, 10 + i, 1);
        assert(!send(LB_STOP) && !send(LB_SIZE) && !arg.result);
    }
    f.inode.i_ino++;
    assert(!send(LB_COLLECT));
    launch_observe(&f, 11, 1);
    assert(!send(LB_STOP) && !send(LB_SIZE) && !arg.result);
    jiffies += 30 * 60 * HZ;
    assert(!send(LB_COLLECT));
    launch_observe(&f, 11, 1);
    assert(!send(LB_STOP) && !send(LB_SIZE) && !arg.result);
    for (unsigned int i = 0; i < ARRAY_SIZE(profiles); i++) {
        profiles[i].key.uid = 10000 + i;
        profiles[i].expires = jiffies + 1;
    }
    victim = 0;
    profiles[5].key.uid = 0;
    assert(select_slot(profiles, &victim) == &profiles[5] && !victim);
    profiles[5].key.uid = 10005;
    profiles[7].expires = jiffies;
    assert(select_slot(profiles, &victim) == &profiles[7] && !victim);
    profiles[7].expires++;
    assert(select_slot(profiles, &victim) == &profiles[0] && victim == 1);
    memset(arg.key.package, 'x', 256);
    assert(send(LB_COLLECT) == -EINVAL);
    return 0;
}
