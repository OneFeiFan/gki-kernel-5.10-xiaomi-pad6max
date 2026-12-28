/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef YUDI_LAUNCH_HINTS_H
#define YUDI_LAUNCH_HINTS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define YUDI_LAUNCH_RANGES 32u
#define YUDI_LAUNCH_MAX_BYTES (1024u * 1024u)
#define YUDI_LAUNCH_CHUNK (64u * 1024u)

struct yudi_launch;

/* A nonzero, never reused lifetime ID for one complete, page-aligned span. */
struct yudi_region {
    uint64_t id;
    void *base;
    size_t bytes;
};

struct yudi_launch_stats {
    size_t attempted_bytes;
    size_t accepted_bytes;
    unsigned int stale_ranges;
};

/* Return the current, still opted-in mapping for id, or false. The owner
 * must keep it mapped and stable until yudi_launch_run returns. */
typedef bool (*yudi_lookup_fn)(void *owner, uint64_t id, struct yudi_region *live);

/* One session per foreground event. Null on failure with errno set. */
struct yudi_launch *yudi_launch_create(size_t budget_bytes);

/* Serialize all calls except cancel. Integer results are 0 or -errno. */
int yudi_launch_record(struct yudi_launch *session, struct yudi_region region);
int yudi_launch_forget(struct yudi_launch *session, uint64_t id);
int yudi_launch_run(struct yudi_launch *session, yudi_lookup_fn lookup,
                    void *owner, struct yudi_launch_stats *stats);

/* Cooperative. Join the runner and all cancel callers before destroy. */
void yudi_launch_cancel(struct yudi_launch *session);
void yudi_launch_destroy(struct yudi_launch *session);

#ifdef __cplusplus
}
#endif
#endif
