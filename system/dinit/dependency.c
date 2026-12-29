#include "dependency.h"
int dinit_dependency_ancestors(const struct dinit_boot_graph *g,size_t index,uint64_t *out) {
    if (!g || !out || !g->finalized || !g->count || g->count>DINIT_GRAPH_MAX || index>=g->count) return -1;
    uint64_t valid=g->count==64 ? UINT64_MAX : (UINT64_C(1)<<g->count)-1;
    uint64_t seen=0,pending=g->nodes[index].dependencies;
    if (pending & ~valid) return -1;
    while (pending) {
        size_t i=0; while (!(pending & (UINT64_C(1)<<i))) ++i;
        uint64_t bit=UINT64_C(1)<<i; pending &= ~bit;
        if (i==index) return -1;
        if (seen & bit) continue;
        seen |= bit;
        uint64_t deps=g->nodes[i].dependencies;
        if (deps & ~valid) return -1;
        pending |= deps & ~seen;
    }
    *out=seen; return 0;
}
int dinit_dependency_observe(const struct dinit_kernel *k,const struct dinit_service *s) {
    if (!k || !k->status || !s) return -1;
    if (s->phase!=DINIT_RUNNING || !s->pid) return 0;
    uint32_t state=0,has_exit=0; int32_t code=0;
    int r=k->status(k->ctx,s->pid,&state,&code,&has_exit);
    if (r==-2 || r==-11) return 0;
    if (r || state<1 || state>3 || has_exit>1 || (state!=3 && has_exit)) return -1;
    return state==2 ? 1 : 0;
}
