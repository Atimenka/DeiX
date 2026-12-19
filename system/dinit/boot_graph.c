#include "boot_graph.h"

static uint64_t bit(size_t n) { return UINT64_C(1) << n; }
static int same_name(const struct dinit_graph_node *n, const char *s, size_t len) {
    if (n->name_len != len) return 0;
    for (size_t i = 0; i < len; ++i) if (n->name[i] != s[i]) return 0;
    return 1;
}
void dinit_graph_init(struct dinit_boot_graph *g) {
    if (g) { g->count = 0; g->finalized = 0; }
}
int dinit_graph_add(struct dinit_boot_graph *g, const char *name, size_t len, size_t *index) {
    if (!g || !name || !len || len > DINIT_GRAPH_NAME_MAX || !index || g->finalized || g->count > DINIT_GRAPH_MAX)
        return DINIT_GRAPH_INVALID;
    if (g->count == DINIT_GRAPH_MAX) return DINIT_GRAPH_LIMIT;
    for (size_t i = 0; i < len; ++i) if ((unsigned char)name[i] < 33 || (unsigned char)name[i] == 127) return DINIT_GRAPH_INVALID;
    for (size_t i = 0; i < g->count; ++i) if (same_name(&g->nodes[i], name, len)) return DINIT_GRAPH_DUPLICATE;
    *index = g->count;
    g->nodes[g->count++] = (struct dinit_graph_node){ name, len, 0, 0, DINIT_GRAPH_PENDING };
    return 0;
}
int dinit_graph_depend(struct dinit_boot_graph *g, size_t stage, size_t dependency) {
    if (!g || g->finalized || g->count > DINIT_GRAPH_MAX || stage >= g->count || dependency >= g->count)
        return DINIT_GRAPH_INVALID;
    g->nodes[stage].dependencies |= bit(dependency);
    return 0;
}
int dinit_graph_finalize(struct dinit_boot_graph *g) {
    if (!g || g->finalized || g->count > DINIT_GRAPH_MAX) return DINIT_GRAPH_INVALID;
    uint64_t done = 0;
    uint8_t waves[DINIT_GRAPH_MAX] = {0};
    size_t remaining = g->count;
    while (remaining) {
        uint64_t layer = 0;
        for (size_t i = 0; i < g->count; ++i) {
            if (done & bit(i)) continue;
            uint64_t deps = g->nodes[i].dependencies;
            if (deps & ~done) continue;
            unsigned wave = 0;
            for (size_t j = 0; j < g->count; ++j)
                if ((deps & bit(j)) && (unsigned)waves[j] + 1 > wave) wave = (unsigned)waves[j] + 1;
            waves[i] = (uint8_t)wave;
            layer |= bit(i);
            --remaining;
        }
        if (!layer) return DINIT_GRAPH_CYCLE;
        done |= layer;
    }
    for (size_t i = 0; i < g->count; ++i) g->nodes[i].wave = waves[i];
    g->finalized = 1;
    return 0;
}
/* A blocked chain can point backwards in input order, hence the fixed-point. */
static void update_blocked(struct dinit_boot_graph *g) {
    int changed;
    do {
        changed = 0;
        for (size_t i = 0; i < g->count; ++i) {
            if (g->nodes[i].state != DINIT_GRAPH_PENDING) continue;
            for (size_t j = 0; j < g->count; ++j) {
                if ((g->nodes[i].dependencies & bit(j)) &&
                    (g->nodes[j].state == DINIT_GRAPH_FAILED || g->nodes[j].state == DINIT_GRAPH_BLOCKED)) {
                    g->nodes[i].state = DINIT_GRAPH_BLOCKED; changed = 1; break;
                }
            }
        }
    } while (changed);
}
static int ready(const struct dinit_boot_graph *g, size_t index) {
    if (g->nodes[index].state != DINIT_GRAPH_PENDING) return 0;
    for (size_t j = 0; j < g->count; ++j)
        if ((g->nodes[index].dependencies & bit(j)) && g->nodes[j].state != DINIT_GRAPH_OK) return 0;
    return 1;
}
int dinit_graph_next(struct dinit_boot_graph *g, size_t *index) {
    if (!g || !g->finalized || g->count > DINIT_GRAPH_MAX || !index) return DINIT_GRAPH_INVALID;
    update_blocked(g);
    size_t best = g->count;
    for (size_t i = 0; i < g->count; ++i)
        if (ready(g, i) && (best == g->count || g->nodes[i].wave < g->nodes[best].wave)) best = i;
    if (best == g->count) return -2;
    *index = best;
    return 0;
}
int dinit_graph_begin(struct dinit_boot_graph *g, size_t index) {
    if (!g || !g->finalized || g->count > DINIT_GRAPH_MAX || index >= g->count || !ready(g, index)) return DINIT_GRAPH_INVALID;
    g->nodes[index].state = DINIT_GRAPH_RUNNING;
    return 0;
}
int dinit_graph_finish(struct dinit_boot_graph *g, size_t index, int succeeded) {
    if (!g || !g->finalized || g->count > DINIT_GRAPH_MAX || index >= g->count ||
        g->nodes[index].state != DINIT_GRAPH_RUNNING || (succeeded != 0 && succeeded != 1)) return DINIT_GRAPH_INVALID;
    g->nodes[index].state = succeeded ? DINIT_GRAPH_OK : DINIT_GRAPH_FAILED;
    return 0;
}
