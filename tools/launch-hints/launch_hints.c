// SPDX-License-Identifier: GPL-2.0-only
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "launch_hints.h"

#include <errno.h>
#include <limits.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/types.h>
#include <unistd.h>

struct hint {
    uint64_t id;
    uintptr_t begin;
    uintptr_t end;
    unsigned int hits;
};

struct yudi_launch {
    pid_t pid;
    size_t page;
    size_t budget;
    unsigned int count;
    bool spent;
    atomic_bool cancelled;
    struct hint hints[YUDI_LAUNCH_RANGES];
};

struct yudi_launch *yudi_launch_create(size_t budget_bytes)
{
    long page = sysconf(_SC_PAGESIZE);
    struct yudi_launch *s;

    if (page <= 0 || YUDI_LAUNCH_CHUNK % (size_t)page || !budget_bytes ||
        budget_bytes > YUDI_LAUNCH_MAX_BYTES || budget_bytes % (size_t)page) {
        errno = EINVAL;
        return NULL;
    }
    s = calloc(1, sizeof(*s));
    if (s) {
        s->pid = getpid();
        s->page = (size_t)page;
        s->budget = budget_bytes;
        atomic_init(&s->cancelled, false);
    }
    return s;
}

static int ready(const struct yudi_launch *s)
{
    if (!s)
        return -EINVAL;
    if (s->pid != getpid())
        return -EXDEV;
    if (atomic_load(&s->cancelled))
        return -ECANCELED;
    return s->spent ? -EALREADY : 0;
}

int yudi_launch_record(struct yudi_launch *s, struct yudi_region r)
{
    uintptr_t lo = (uintptr_t)r.base, hi;
    int rc = ready(s);

    if (rc)
        return rc;
    if (!r.id || !lo || !r.bytes || r.bytes > UINTPTR_MAX - lo ||
        lo % s->page || r.bytes % s->page)
        return -EINVAL;
    hi = lo + r.bytes;
#if defined(__aarch64__) && UINTPTR_MAX > UINT32_MAX
    /* Reject tagged aliases before comparing virtual spans. */
    if ((lo >> 56) || ((hi - 1) >> 56))
        return -EINVAL;
#endif
    for (unsigned int i = 0; i < s->count; ++i) {
        struct hint *h = &s->hints[i];

        if (r.id == h->id) {
            if (lo != h->begin || hi != h->end)
                return -ESTALE;
            if (h->hits < UINT_MAX)
                ++h->hits;
            return 0;
        }
        if (lo < h->end && h->begin < hi)
            return -EEXIST;
    }
    if (s->count == YUDI_LAUNCH_RANGES)
        return -ENOSPC;
    s->hints[s->count++] = (struct hint){r.id, lo, hi, 1};
    return 0;
}

int yudi_launch_forget(struct yudi_launch *s, uint64_t id)
{
    int rc = ready(s);

    if (rc)
        return rc;
    for (unsigned int i = 0; i < s->count; ++i) {
        if (s->hints[i].id == id) {
            --s->count;
            if (i < s->count)
                memmove(s->hints + i, s->hints + i + 1,
                        (s->count - i) * sizeof(s->hints[0]));
            s->hints[s->count] = (struct hint){0};
            return 0;
        }
    }
    return -ENOENT;
}

static struct hint *next_hint(struct yudi_launch *s)
{
    struct hint *best = NULL;

    for (unsigned int i = 0; i < s->count; ++i) {
        struct hint *h = &s->hints[i];

        if (h->hits && (!best || h->hits > best->hits))
            best = h;
    }
    if (best)
        best->hits = 0;
    return best;
}

int yudi_launch_run(struct yudi_launch *s, yudi_lookup_fn lookup,
                    void *owner, struct yudi_launch_stats *stats)
{
    struct hint *h;
    size_t remaining;
    int rc = ready(s);

    if (!stats)
        return -EINVAL;
    *stats = (struct yudi_launch_stats){0};
    if (rc)
        return rc;
    if (!lookup)
        return -EINVAL;
    s->spent = true;
    remaining = s->budget;
    while (remaining && (h = next_hint(s))) {
        struct yudi_region live = {0};

        if (atomic_load(&s->cancelled))
            return -ECANCELED;
        if (!lookup(owner, h->id, &live) || live.id != h->id ||
            (uintptr_t)live.base != h->begin || live.bytes != h->end - h->begin) {
            ++stats->stale_ranges;
            continue;
        }
        for (uintptr_t p = h->begin; p < h->end && remaining;) {
            size_t n = remaining;

            if (n > h->end - p)
                n = h->end - p;
            if (n > YUDI_LAUNCH_CHUNK)
                n = YUDI_LAUNCH_CHUNK;
            if (s->pid != getpid())
                return -EXDEV;
            if (atomic_load(&s->cancelled))
                return -ECANCELED;
            /* A failed call may already have advised part of the range. */
            remaining -= n;
            stats->attempted_bytes += n;
            if (madvise((void *)p, n, MADV_WILLNEED) < 0)
                return -errno;
            stats->accepted_bytes += n;
            p += n;
        }
    }
    return atomic_load(&s->cancelled) ? -ECANCELED : 0;
}

void yudi_launch_cancel(struct yudi_launch *s)
{
    if (s)
        atomic_store(&s->cancelled, true);
}

void yudi_launch_destroy(struct yudi_launch *s)
{
    free(s);
}
