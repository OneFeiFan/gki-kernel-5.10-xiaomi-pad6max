// SPDX-License-Identifier: GPL-2.0-only
/* Link with --wrap=madvise and --wrap=getpid. No real I/O or child process. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "launch_hints.h"

#include <assert.h>
#include <errno.h>
#include <sys/mman.h>
#include <sys/types.h>
#include <unistd.h>

enum { STEP = YUDI_LAUNCH_CHUNK };
static _Alignas(STEP) unsigned char data[(YUDI_LAUNCH_RANGES + 1) * STEP];
static struct yudi_region live[4];
static struct yudi_launch *session;
static size_t page, lengths[4];
static void *starts[4];
static int calls, cancel_at, error_at;
static pid_t pid = 17;

pid_t __wrap_getpid(void)
{
    return pid;
}

int __wrap_madvise(void *base, size_t bytes, int advice)
{
    assert(calls < 4 && advice == MADV_WILLNEED);
    assert(bytes && bytes <= STEP && !(bytes % page) && !((uintptr_t)base % page));
    starts[calls] = base;
    lengths[calls++] = bytes;
    if (calls == cancel_at)
        yudi_launch_cancel(session);
    if (calls == error_at) {
        errno = ENOMEM;
        return -1;
    }
    return 0;
}

static bool lookup(void *owner, uint64_t id, struct yudi_region *out)
{
    assert(owner == live && id && id <= 4);
    *out = live[id - 1];
    return out->id != 0;
}

int main(void)
{
    struct yudi_launch_stats stats;
    struct yudi_region a, b, c, d;

    page = (size_t)sysconf(_SC_PAGESIZE);
    assert(page && STEP % page == 0);
    assert(!yudi_launch_create(0));
    assert(!yudi_launch_create(page - 1));
    assert(!yudi_launch_create(YUDI_LAUNCH_MAX_BYTES + page));
    session = yudi_launch_create(2 * page);
    assert(session);
    a = live[0] = (struct yudi_region){1, data, page};
    b = live[1] = (struct yudi_region){2, data + page, page};
    c = live[2] = (struct yudi_region){3, data + 2 * page, 3 * page};
    d = live[3] = (struct yudi_region){4, data + 5 * page, page};
    assert(yudi_launch_record(session, (struct yudi_region){5, data + 1, page}) == -EINVAL);
    assert(yudi_launch_record(session, (struct yudi_region){5, data, 1}) == -EINVAL);
    assert(yudi_launch_record(session, (struct yudi_region){5, data, SIZE_MAX}) == -EINVAL);
    assert(!yudi_launch_record(session, a));
    assert(yudi_launch_record(session, (struct yudi_region){5, data, page}) == -EEXIST);
    assert(yudi_launch_record(session, (struct yudi_region){1, data, 2 * page}) == -ESTALE);
    assert(!yudi_launch_record(session, b));
    assert(!yudi_launch_record(session, c));
    assert(!yudi_launch_record(session, d));
    assert(!yudi_launch_record(session, c));
    assert(!yudi_launch_forget(session, 2));
    assert(yudi_launch_forget(session, 2) == -ENOENT);
    assert(yudi_launch_run(session, NULL, live, &stats) == -EINVAL);
    ++pid;
    assert(yudi_launch_run(session, lookup, live, &stats) == -EXDEV && !calls);
    --pid;
    assert(!yudi_launch_run(session, lookup, live, &stats));
    assert(starts[0] == c.base && stats.accepted_bytes == 2 * page);
    assert(calls == (page == STEP ? 2 : 1));
    assert(yudi_launch_run(session, lookup, live, &stats) == -EALREADY);
    yudi_launch_destroy(session);

    calls = 0;
    session = yudi_launch_create(4 * page);
    assert(!yudi_launch_record(session, a));
    assert(!yudi_launch_record(session, b));
    assert(!yudi_launch_record(session, c));
    assert(!yudi_launch_record(session, d));
    live[0].id = 9; /* same address, new lifetime */
    live[1].base = a.base;
    live[2].bytes = page;
    live[3].id = 0;
    assert(!yudi_launch_run(session, lookup, live, &stats));
    assert(!calls && stats.stale_ranges == 4 && stats.attempted_bytes == 0);
    yudi_launch_destroy(session);

    for (int i = 0; i < 3; ++i) {
        session = yudi_launch_create(3 * STEP);
        calls = 0;
        cancel_at = i == 1 ? 1 : 0;
        error_at = i == 2 ? 2 : 0;
        live[0] = (struct yudi_region){1, data, 3 * STEP};
        assert(!yudi_launch_record(session, live[0]));
        if (!i)
            yudi_launch_cancel(session);
        int rc = yudi_launch_run(session, lookup, live, &stats);
        assert(rc == (i == 2 ? -ENOMEM : -ECANCELED));
        assert(calls == i && stats.attempted_bytes == (size_t)i * STEP);
        assert(stats.accepted_bytes == (i ? STEP : 0));
        if (i == 2)
            assert(starts[1] == data + STEP && lengths[1] == STEP);
        yudi_launch_destroy(session);
    }

    session = yudi_launch_create(page);
    for (unsigned int i = 0; i < YUDI_LAUNCH_RANGES; ++i)
        assert(!yudi_launch_record(session, (struct yudi_region){i + 1, data + i * page, page}));
    assert(yudi_launch_record(session, (struct yudi_region){99, data + YUDI_LAUNCH_RANGES * page, page}) == -ENOSPC);
    assert(!yudi_launch_forget(session, YUDI_LAUNCH_RANGES));
    yudi_launch_destroy(session);
    return 0;
}
