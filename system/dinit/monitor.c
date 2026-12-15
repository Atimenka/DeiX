#include "monitor.h"

enum { NOT_FOUND=-2, AGAIN=-11, TIMED_OUT=-110 };
static enum dinit_monitor_result convert(enum dinit_step_result r) {
    switch (r) {
        case DINIT_STEP_IDLE: return DINIT_MONITOR_IDLE;
        case DINIT_STEP_PROGRESS: return DINIT_MONITOR_PROGRESS;
        case DINIT_STEP_CONFLICT: return DINIT_MONITOR_CONFLICT;
        case DINIT_STEP_EXHAUSTED: return DINIT_MONITOR_EXHAUSTED;
        default: return DINIT_MONITOR_ERROR;
    }
}
enum dinit_monitor_result dinit_monitor_step(struct dinit_monitor *m, const struct dinit_kernel *k,
    const struct dinit_monitor_io *io, uint64_t now) {
    if (!m || !m->controller || !k || !k->poll || !io || !io->observe || !io->stop || !m->timeout_ms)
        return DINIT_MONITOR_ERROR;
    if (m->uncertain) return DINIT_MONITOR_UNCERTAIN;
    struct dinit_controller *c=m->controller;
    struct dinit_service *s=&c->service;
    if (m->stop_token) {
        int32_t status=0; uint32_t pid=0;
        int r=k->poll(k->ctx,m->stop_token,&status,&pid);
        if (r==AGAIN) return DINIT_MONITOR_IDLE;
        if (r!=0 || (status==0 && pid!=m->stop_pid)) {
            m->uncertain=1; return DINIT_MONITOR_UNCERTAIN;
        }
        uint32_t stopped=m->stop_pid; m->stop_token=0; m->stop_pid=0;
        if (status==0) {
            /* The worker has already stopped and reaped this exact PID. */
            if (s->phase!=DINIT_RUNNING || s->pid!=stopped) { m->uncertain=1; return DINIT_MONITOR_UNCERTAIN; }
            dinit_process_exited(s,stopped,TIMED_OUT,now);
            return DINIT_MONITOR_PROGRESS;
        }
        if (status==NOT_FOUND) {
            /* It may have exited before stop; the normal controller must
             * discover/reap it. Missing status remains uncertain and cannot
             * be taken as permission to start a new instance. */
            return DINIT_MONITOR_PROGRESS;
        }
        m->uncertain=1; return DINIT_MONITOR_UNCERTAIN;
    }
    enum dinit_step_result r=dinit_controller_step(c,k,now);
    if (r!=DINIT_STEP_IDLE && r!=DINIT_STEP_PROGRESS) return convert(r);
    if (s->phase!=DINIT_RUNNING) return convert(r);
    uint32_t health=0;
    int observed=io->observe(io->ctx,s->pid,m->timeout_ms,&health);
    if (observed==NOT_FOUND || observed==AGAIN) return convert(r);
    if (observed!=0 || health<1 || health>3) return DINIT_MONITOR_ERROR;
    if (health!=3) return convert(r);
    long token=io->stop(io->ctx,c->name,c->name_len,s->pid);
    if (token==AGAIN) return convert(r);
    if (token<=0) return DINIT_MONITOR_ERROR;
    m->stop_token=(uint64_t)token; m->stop_pid=s->pid;
    return DINIT_MONITOR_PROGRESS;
}
