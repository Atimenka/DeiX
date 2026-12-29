#ifndef DEIX_DINIT_FLEET_H
#define DEIX_DINIT_FLEET_H
#include "monitor.h"
#include "boot_graph.h"

/* Experimental post-bootstrap dispatcher. It does not implement dependency
 * readiness, shutdown, persistent recovery, or replacement of kernel Dinit. */
#define DINIT_FLEET_MAX 64u
struct dinit_fleet_entry {
    struct dinit_controller *controller;
    /* Optional heartbeat monitor; must refer to this exact controller. */
    struct dinit_monitor *monitor;
};
struct dinit_fleet {
    struct dinit_fleet_entry *entries;
    size_t count, next;
    /* Optional finalized graph in matching entry order. Keep it immutable. */
    const struct dinit_boot_graph *dependencies;
};
enum dinit_fleet_result { DINIT_FLEET_ERROR=-1, DINIT_FLEET_IDLE=0,
    DINIT_FLEET_PROGRESS=1, DINIT_FLEET_CONFLICT=2,
    DINIT_FLEET_EXHAUSTED=3, DINIT_FLEET_UNCERTAIN=4,
    DINIT_FLEET_WAIT_DEPENDENCY=5 };
/* Executes at most one nonblocking controller step, in round-robin order.
 * Each valid call sets *index to the entry observed, even when that entry
 * fails. Invalid topology leaves *index and all service state unchanged.
 * With a graph, a start or adoption from IDLE/BACKOFF is held while any direct
 * or transitive prerequisite is not observed Running. Status is a snapshot,
 * not readiness or an atomic guarantee against a dependency exiting afterwards.
 * Existing, in-flight and conflict-verification services are still observed
 * when a dependency fails.
 * Without a graph no dependency checks are made. The owner must handle
 * reported errors and call repeatedly; idle is not a fleet-wide health check. */
enum dinit_fleet_result dinit_fleet_step(struct dinit_fleet *, const struct dinit_kernel *,
    const struct dinit_monitor_io *, uint64_t now, size_t *index);
#endif
