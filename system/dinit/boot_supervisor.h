#ifndef DEIX_DINIT_BOOT_SUPERVISOR_H
#define DEIX_DINIT_BOOT_SUPERVISOR_H
#include "boot_graph.h"
#include "controller.h"
/* Prototype startup driver. Exactly one controller per graph node, in graph
 * order. The graph and controllers must remain owned by the same caller for
 * the entire operation; serialize calls. It does not monitor services after
 * boot, process kernel tasks, implement login gating, or provide recovery. */
struct dinit_boot_supervisor {
    struct dinit_boot_graph *graph;
    struct dinit_controller *controllers;
    size_t count;
};
enum dinit_boot_result { DINIT_BOOT_ERROR = -1, DINIT_BOOT_IDLE = 0,
    DINIT_BOOT_PROGRESS = 1, DINIT_BOOT_COMPLETE = 2, DINIT_BOOT_FAILED = 3 };
enum dinit_boot_result dinit_boot_step(struct dinit_boot_supervisor *, const struct dinit_kernel *, uint64_t now);
#endif
