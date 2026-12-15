#include "fleet.h"

static int valid(const struct dinit_fleet *f, const struct dinit_kernel *k,
                 const struct dinit_monitor_io *io, const size_t *index) {
    if (!f || !k || !index || !f->entries || !f->count || f->count>DINIT_FLEET_MAX || f->next>=f->count ||
        !k->snapshot || !k->status || !k->reap || !k->start || !k->poll || !k->zombie) return 0;
    for (size_t i=0;i<f->count;++i) {
        const struct dinit_controller *c=f->entries[i].controller;
        const struct dinit_monitor *m=f->entries[i].monitor;
        if (!c || !c->name || !c->name_len || c->name_len>128 ||
            (m && (m->controller!=c || !m->timeout_ms || !io || !io->observe || !io->stop))) return 0;
        for (size_t j=0;j<i;++j) {
            const struct dinit_controller *other=f->entries[j].controller;
            if (other==c) return 0;
            if (other->name_len==c->name_len) {
                size_t n=0; while (n<c->name_len && other->name[n]==c->name[n]) ++n;
                if (n==c->name_len) return 0;
            }
        }
    }
    return 1;
}

enum dinit_fleet_result dinit_fleet_step(struct dinit_fleet *f, const struct dinit_kernel *k,
    const struct dinit_monitor_io *io, uint64_t now, size_t *index) {
    if (!valid(f,k,io,index)) return DINIT_FLEET_ERROR;
    size_t i=f->next;
    f->next=(i+1==f->count) ? 0 : i+1;
    *index=i;
    struct dinit_fleet_entry *entry=&f->entries[i];
    if (entry->monitor) {
        switch (dinit_monitor_step(entry->monitor,k,io,now)) {
            case DINIT_MONITOR_IDLE: return DINIT_FLEET_IDLE;
            case DINIT_MONITOR_PROGRESS: return DINIT_FLEET_PROGRESS;
            case DINIT_MONITOR_CONFLICT: return DINIT_FLEET_CONFLICT;
            case DINIT_MONITOR_EXHAUSTED: return DINIT_FLEET_EXHAUSTED;
            case DINIT_MONITOR_UNCERTAIN: return DINIT_FLEET_UNCERTAIN;
            default: return DINIT_FLEET_ERROR;
        }
    }
    switch (dinit_controller_step(entry->controller,k,now)) {
        case DINIT_STEP_IDLE: return DINIT_FLEET_IDLE;
        case DINIT_STEP_PROGRESS: return DINIT_FLEET_PROGRESS;
        case DINIT_STEP_CONFLICT: return DINIT_FLEET_CONFLICT;
        case DINIT_STEP_EXHAUSTED: return DINIT_FLEET_EXHAUSTED;
        default: return DINIT_FLEET_ERROR;
    }
}
