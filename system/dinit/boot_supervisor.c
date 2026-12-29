#include "boot_supervisor.h"
#include "dependency.h"

static int valid(const struct dinit_boot_supervisor *b, const struct dinit_kernel *k) {
    if (!b || !b->graph || !b->controllers || !k || !k->snapshot || !k->status || !k->reap || !k->start || !k->poll || !k->zombie ||
        !b->graph->finalized || b->count != b->graph->count || b->count > DINIT_GRAPH_MAX) return 0;
    for (size_t i = 0; i < b->count; ++i) {
        const struct dinit_controller *c = &b->controllers[i];
        const struct dinit_graph_node *n = &b->graph->nodes[i];
        if (!c->name || !n->name || !c->name_len || c->name_len != n->name_len || c->name_len > DINIT_GRAPH_NAME_MAX) return 0;
        for (size_t j = 0; j < c->name_len; ++j) if (c->name[j] != n->name[j]) return 0;
    }
    return 1;
}
enum dinit_boot_result dinit_boot_step(struct dinit_boot_supervisor *b, const struct dinit_kernel *k, uint64_t now) {
    if (!valid(b, k)) return DINIT_BOOT_ERROR;
    struct dinit_boot_graph *g = b->graph;
    for (size_t i = 0; i < b->count; ++i) {
        if (g->nodes[i].state != DINIT_GRAPH_RUNNING) continue;
        struct dinit_controller *c = &b->controllers[i];
        /* A graph OK result is historical. Before a new start/adoption,
         * re-observe all ancestors; never abandon already in-flight requests.
         * Skip blocked nodes so unrelated startup can continue. */
        if (c->service.phase==DINIT_IDLE || c->service.phase==DINIT_BACKOFF) {
            uint64_t deps=0; int waiting=0;
            if (dinit_dependency_ancestors(g,i,&deps)) return DINIT_BOOT_ERROR;
            for (size_t j=0;j<b->count;++j) if (deps & (UINT64_C(1)<<j)) {
                int running=dinit_dependency_observe(k,&b->controllers[j].service);
                if (running<0) return DINIT_BOOT_ERROR;
                if (!running) { waiting=1; break; }
            }
            if (waiting) continue;
        }
        enum dinit_step_result r = dinit_controller_step(c, k, now);
        if (r == DINIT_STEP_ERROR || r == DINIT_STEP_CONFLICT || r == DINIT_STEP_EXHAUSTED ||
            c->service.phase == DINIT_EXITED) {
            if (dinit_graph_finish(g, i, 0)) return DINIT_BOOT_ERROR;
            return DINIT_BOOT_PROGRESS;
        }
        if (c->service.phase == DINIT_RUNNING) {
            int running=dinit_dependency_observe(k,&c->service);
            if (running==1) {
                if (dinit_graph_finish(g, i, 1)) return DINIT_BOOT_ERROR;
                return DINIT_BOOT_PROGRESS;
            }
            if (running<0) return DINIT_BOOT_ERROR;
        }
        if (r == DINIT_STEP_PROGRESS) return DINIT_BOOT_PROGRESS;
    }
    size_t next;
    int r = dinit_graph_next(g, &next);
    if (!r) return dinit_graph_begin(g, next) ? DINIT_BOOT_ERROR : DINIT_BOOT_PROGRESS;
    if (r != -2) return DINIT_BOOT_ERROR;
    int pending = 0, failed = 0;
    for (size_t i = 0; i < b->count; ++i) {
        unsigned state = g->nodes[i].state;
        if (state == DINIT_GRAPH_PENDING || state == DINIT_GRAPH_RUNNING) pending = 1;
        else if (state == DINIT_GRAPH_FAILED || state == DINIT_GRAPH_BLOCKED) failed = 1;
        else if (state != DINIT_GRAPH_OK) return DINIT_BOOT_ERROR;
    }
    if (pending) return DINIT_BOOT_IDLE;
    if (failed) return DINIT_BOOT_FAILED;
    /* Historical graph success is not a live fleet observation. Check all
     * recorded PIDs once more before announcing completion. The observations
     * are sequential, so this cannot provide an atomic readiness guarantee. */
    for (size_t i=0;i<b->count;++i) {
        int running=dinit_dependency_observe(k,&b->controllers[i].service);
        if (running<0) return DINIT_BOOT_ERROR;
        if (!running) return DINIT_BOOT_IDLE;
    }
    return DINIT_BOOT_COMPLETE;
}
