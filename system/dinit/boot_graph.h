#ifndef DEIX_DINIT_BOOT_GRAPH_H
#define DEIX_DINIT_BOOT_GRAPH_H
#include <stddef.h>
#include <stdint.h>

/* Bounded, allocation-free boot dependency policy. The caller owns the graph
 * and marks a stage successful only after its operation has actually succeeded.
 * This is a policy component, not a kernel API or a Dinit bootstrap. */
#define DINIT_GRAPH_MAX 64
#define DINIT_GRAPH_NAME_MAX 128

enum dinit_graph_state { DINIT_GRAPH_PENDING, DINIT_GRAPH_RUNNING,
    DINIT_GRAPH_OK, DINIT_GRAPH_FAILED, DINIT_GRAPH_BLOCKED };
enum dinit_graph_error { DINIT_GRAPH_INVALID = -22, DINIT_GRAPH_DUPLICATE = -17,
    DINIT_GRAPH_LIMIT = -75, DINIT_GRAPH_CYCLE = -40 };
struct dinit_graph_node {
    const char *name; /* Immutable and alive for the graph's entire lifetime. */
    size_t name_len;
    uint64_t dependencies;
    uint8_t wave, state;
};
struct dinit_boot_graph {
    struct dinit_graph_node nodes[DINIT_GRAPH_MAX];
    size_t count;
    int finalized;
};
void dinit_graph_init(struct dinit_boot_graph *);
/* Adds a uniquely named stage; index is returned only on success. */
int dinit_graph_add(struct dinit_boot_graph *, const char *, size_t, size_t *index);
/* References must be existing indices. A repeated edge is harmless. */
int dinit_graph_depend(struct dinit_boot_graph *, size_t stage, size_t dependency);
/* Detects cycles before committing any waves or allowing execution. */
int dinit_graph_finalize(struct dinit_boot_graph *);
/* Marks stages with failed/blocked prerequisites blocked, then returns the
 * lowest-wave, earliest-added ready pending stage. Returns -2 when none ready;
 * inspect node states to distinguish completion, waiting, and failure. */
int dinit_graph_next(struct dinit_boot_graph *, size_t *index);
/* State changes must be paired; duplicate/stale results are rejected. */
int dinit_graph_begin(struct dinit_boot_graph *, size_t index);
int dinit_graph_finish(struct dinit_boot_graph *, size_t index, int succeeded);
#endif
