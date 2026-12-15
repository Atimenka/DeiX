#ifndef DEIX_DINIT_MONITOR_H
#define DEIX_DINIT_MONITOR_H
#include "controller.h"
/* Experimental userspace heartbeat policy. For a manager with a single owner
 * of the controller, timeout_ms > 0 and a service with HEARTBEAT capability.
 * stop is asynchronous, PID-checked, and follows the service RPC token ABI. */
struct dinit_monitor_io {
    void *ctx;
    int (*observe)(void *, uint32_t pid, uint64_t timeout_ms, uint32_t *health);
    long (*stop)(void *, const char *name, size_t len, uint32_t expected_pid);
};
struct dinit_monitor {
    struct dinit_controller *controller;
    uint64_t timeout_ms, stop_token;
    uint32_t stop_pid;
    int uncertain;
};
enum dinit_monitor_result { DINIT_MONITOR_ERROR=-1, DINIT_MONITOR_IDLE=0,
    DINIT_MONITOR_PROGRESS=1, DINIT_MONITOR_CONFLICT=2,
    DINIT_MONITOR_EXHAUSTED=3, DINIT_MONITOR_UNCERTAIN=4 };
/* Unknown stop tokens/results fail closed: no further actions are made until
 * the caller performs explicit recovery. Process status can be stale. */
enum dinit_monitor_result dinit_monitor_step(struct dinit_monitor *, const struct dinit_kernel *,
    const struct dinit_monitor_io *, uint64_t now);
#endif
