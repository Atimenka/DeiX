#ifndef DEIX_DINIT_CONTROLLER_H
#define DEIX_DINIT_CONTROLLER_H
#include "reconcile.h"

/* Nonblocking supervisor step. Kernel interactions are injected so this exact
 * control loop can be exercised without a running kernel. All results are
 * snapshots; the supervisor is the sole submitter for its service identity.
 * Unknown start completions retain the pending token and return CONFLICT;
 * explicit recovery is required before any new start. */
struct dinit_kernel {
    void *ctx;
    int (*snapshot)(void *, const char *, size_t, struct dinit_snapshot *, char *, size_t);
    int (*status)(void *, uint32_t, uint32_t *, int32_t *, uint32_t *);
    int (*reap)(void *, const char *, size_t, uint32_t, int32_t *);
    /* The private service worker can set capabilities, but currently always
     * creates UID 0. The kernel revalidates all grants. */
    long (*start)(void *, const char *, size_t, const char *, size_t, uint64_t caps);
    int (*poll)(void *, uint64_t, int32_t *, uint32_t *);
    /* 0 if an unreaped zombie of this name exists, -2 if none; other errors
     * mean unknown. Its metadata is insufficient for automatic adoption. */
    int (*zombie)(void *, const char *, size_t, uint32_t *pid, int32_t *code);
};
struct dinit_controller {
    struct dinit_service service;
    const char *name;
    size_t name_len;
};
enum dinit_step_result { DINIT_STEP_IDLE, DINIT_STEP_PROGRESS, DINIT_STEP_CONFLICT, DINIT_STEP_ERROR, DINIT_STEP_EXHAUSTED };
enum dinit_step_result dinit_controller_step(struct dinit_controller *, const struct dinit_kernel *, uint64_t now);
#endif
