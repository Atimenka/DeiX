#include "stop.h"

enum { NOT_FOUND=-2, AGAIN=-11 };
static enum dinit_stop_result uncertain(struct dinit_stop *op) {
    op->uncertain=1; return DINIT_STOP_UNCERTAIN;
}
static enum dinit_stop_result done(struct dinit_stop *op) {
    struct dinit_service *s=&op->controller->service;
    s->phase=DINIT_EXITED; s->pid=0; s->token=0;
    op->token=0; op->pid=0; op->done=1; return DINIT_STOP_DONE;
}
enum dinit_stop_result dinit_stop_step(struct dinit_stop *op, const struct dinit_kernel *k,
    const struct dinit_monitor_io *io) {
    if (!op || !op->controller || !k || !k->status || !k->reap || !k->poll ||
        !io || !io->stop || !op->controller->name || !op->controller->name_len ||
        op->controller->name_len>128) return DINIT_STOP_ERROR;
    if (op->uncertain) return DINIT_STOP_UNCERTAIN;
    if (op->done) return DINIT_STOP_DONE;
    struct dinit_controller *c=op->controller;
    struct dinit_service *s=&c->service;
    if (s->phase!=DINIT_RUNNING || !s->pid) return DINIT_STOP_ERROR;
    if ((op->token && !op->pid) || (op->pid && op->pid!=s->pid)) return uncertain(op);
    if (op->token) {
        int32_t status=0; uint32_t pid=0;
        int r=k->poll(k->ctx,op->token,&status,&pid);
        if (r==AGAIN) return DINIT_STOP_IDLE;
        if (r!=0) return uncertain(op);
        if (status==0) return pid==op->pid ? done(op) : uncertain(op);
        /* A worker can report ENOENT if the process exited just before stop.
         * Query and reap that exact tracked PID; do not infer success. */
        if (status!=NOT_FOUND) return uncertain(op);
        op->token=0; op->checking_exit=1; return DINIT_STOP_PROGRESS;
    }
    uint32_t state=0,has_exit=0; int32_t code=0;
    int r=k->status(k->ctx,s->pid,&state,&code,&has_exit);
    if (r==AGAIN) return DINIT_STOP_IDLE;
    if (r!=0) return uncertain(op);
    if (state==3 && has_exit==1) {
        int32_t reaped=0;
        r=k->reap(k->ctx,c->name,c->name_len,s->pid,&reaped);
        if (r==AGAIN) return DINIT_STOP_IDLE;
        if (r!=0 || reaped!=code) return uncertain(op);
        return done(op);
    }
    if ((state!=1 && state!=2) || has_exit || op->checking_exit) return uncertain(op);
    long token=io->stop(io->ctx,c->name,c->name_len,s->pid);
    if (token==AGAIN) return DINIT_STOP_IDLE;
    if (token<=0) return DINIT_STOP_ERROR;
    op->pid=s->pid; op->token=(uint64_t)token;
    return DINIT_STOP_PROGRESS;
}
