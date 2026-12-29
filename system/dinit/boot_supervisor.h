#ifndef DEIX_DINIT_BOOT_SUPERVISOR_H
#define DEIX_DINIT_BOOT_SUPERVISOR_H
#include "boot_graph.h"
#include "controller.h"
/* Prototype startup driver. Exactly one controller per graph node, in graph
 * order. The graph and controllers must remain owned by the same caller for
 * the entire operation; serialize calls. Before a start or adoption from IDLE
 * or BACKOFF, all transitive prerequisites must be freshly observed Running.
 * A blocked node does not prevent independent nodes, submitted starts or
 * conflict verification from progressing.
 * Completion re-observes every service. These observations are sequential and
 * can go stale immediately: they do not establish readiness or an atomic
 * healthy fleet. Missing prerequisites can leave boot waiting indefinitely;
 * this code does not repair them. It does not monitor services after boot,
 * process kernel tasks, implement login gating, or provide recovery. */
struct dinit_boot_supervisor {
    struct dinit_boot_graph *graph;
    struct dinit_controller *controllers;
    size_t count;
};
enum dinit_boot_result { DINIT_BOOT_ERROR = -1, DINIT_BOOT_IDLE = 0,
    DINIT_BOOT_PROGRESS = 1, DINIT_BOOT_COMPLETE = 2, DINIT_BOOT_FAILED = 3 };
enum dinit_boot_result dinit_boot_step(struct dinit_boot_supervisor *, const struct dinit_kernel *, uint64_t now);
#endif
