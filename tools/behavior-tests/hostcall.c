/* Synchronous copy hooks interleave cancellation with an in-flight read/write. */
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>

typedef uint64_t u64;
struct file;
struct inode;
#define HC_MAX 64
#define __user
#define READ_ONCE(x) (x)
static int locked, fail_at, cancel_at, released, retries, done;
#define wait_event_interruptible(q, cond) ((cond) ? 0 : -EAGAIN)
#define wake_up_interruptible(q) (retries++)
#define wake_up(q) (done++)
#define spin_lock(p) do { assert(!locked); locked = 1; } while (0)
#define spin_unlock(p) do { assert(locked); locked = 0; } while (0)
#define kvfree(p) do { assert(!locked && (p) != hc_buf); free(p); released++; } while (0)
/* STATE */

static void publish(u64 seq)
{
    if (!hc_buf)
        hc_buf = calloc(1, HC_MAX);
    assert(hc_buf);
    hc_state = HC_READY;
    hc_seq = seq;
    hc_len = 8;
    hc_open = 1;
    memcpy(hc_buf, "request!", 8);
}

static int copy_bytes(void *dst, const void *src, size_t len)
{
    assert(!locked);
    if (fail_at && !--fail_at)
        return 1;
    if (cancel_at && !--cancel_at) {
        u64 next = hc_seq + 1;
        spin_lock(&hc_lock);
        hc_cancel_locked();
        assert(!hc_buf && !hc_seq && hc_state == HC_IDLE);
        spin_unlock(&hc_lock);
        publish(next);
    }
    memcpy(dst, src, len);
    return 0;
}
#define copy_to_user copy_bytes
#define copy_from_user copy_bytes
/* FUNCTIONS */

int main(void)
{
    u64 msg[2] = {0};
    char *buf = (char *)msg;
    publish(1);
    assert(hc_read(NULL, buf, 8, NULL) == -EMSGSIZE && hc_state == HC_READY);
    for (int i = 1; i <= 2; i++) {
        fail_at = i;
        assert(hc_read(NULL, buf, 16, NULL) == -EFAULT);
        assert(hc_state == HC_READY && retries == i);
    }
    assert(hc_read(NULL, buf, 16, NULL) == 16 && hc_state == HC_READ);
    assert(msg[0] == 1 && !memcmp(buf + 8, "request!", 8));
    memcpy(buf + 8, "replied!", 8);
    msg[0] = 0;
    assert(hc_write(NULL, buf, 16, NULL) == -ESTALE && hc_state == HC_READ);
    msg[0] = 1;
    fail_at = 2;
    assert(hc_write(NULL, buf, 16, NULL) == -EFAULT && hc_state == HC_READ);
    assert(!done && hc_write(NULL, buf, 16, NULL) == 16 && done == 1);
    assert(hc_state == HC_REPLIED && hc_len == 8 && !memcmp(hc_buf, "replied!", 8));
    hc_dev_release(NULL, NULL);
    assert(hc_state == HC_REPLIED && !hc_open);

    publish(2);
    cancel_at = 2;
    assert(hc_read(NULL, buf, 16, NULL) == -ESTALE && released == 1);
    assert(hc_state == HC_READY && hc_seq == 3);
    assert(hc_read(NULL, buf, 16, NULL) == 16 && msg[0] == 3);
    memcpy(buf + 8, "obsolete", 8);
    cancel_at = 2;
    assert(hc_write(NULL, buf, 16, NULL) == -ESTALE && released == 2);
    assert(hc_state == HC_READY && hc_seq == 4 && !memcmp(hc_buf, "request!", 8));
    hc_dev_release(NULL, NULL);
    assert(!locked && !hc_open && hc_state == HC_IDLE && !hc_seq && done == 3);
    free(hc_buf);
    puts("short read, copy retry, last close, stale read/write and buffer handoff OK");
}
