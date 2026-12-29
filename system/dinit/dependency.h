#ifndef DEIX_DINIT_DEPENDENCY_H
#define DEIX_DINIT_DEPENDENCY_H
#include "boot_graph.h"
#include "controller.h"
/* Internal bounded dependency helpers. Graph and controllers must remain
 * immutable and exclusively owned during each step. Not readiness checks. */
/* Compute direct and transitive prerequisite indices. Output unchanged on
 * invalid input; the graph must have been finalized and not modified. */
int dinit_dependency_ancestors(const struct dinit_boot_graph *, size_t index, uint64_t *out);
/* 1 = recorded PID observed Running, 0 = absent/transient/not running,
 * -1 = malformed response or non-transient error. This point-in-time result
 * can become stale immediately after the callback returns. */
int dinit_dependency_observe(const struct dinit_kernel *, const struct dinit_service *);
#endif
