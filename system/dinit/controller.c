#include "controller.h"

/* -ENOENT and -EAGAIN values of the private process ABI. */
enum { NOT_FOUND = -2, AGAIN = -11 };

enum dinit_step_result dinit_controller_step(struct dinit_controller *c, const struct dinit_kernel *k, uint64_t now) {
    if (!c || !k || !k->snapshot || !k->status || !k->reap || !k->start || !k->poll || !k->zombie ||
        !c->name || !c->name_len || c->name_len > 128) return DINIT_STEP_ERROR;
    struct dinit_service *s = &c->service;
    if (s->phase == DINIT_START_PENDING) {
        int32_t result = 0; uint32_t pid = 0;
        int r = k->poll(k->ctx, s->token, &result, &pid);
        if (r == AGAIN) return DINIT_STEP_IDLE;
        if (r == NOT_FOUND) {
            /* Unknown completion does not prove the operation has finished:
             * a purged worker can still be starting a process. In particular,
             * a missing live snapshot and zombie cannot establish failure.
             * Retain the token and require explicit recovery, never resubmit. */
            return DINIT_STEP_CONFLICT;
        }
        if (r != 0) return DINIT_STEP_ERROR;
        if (dinit_start_result(s, s->token, result, pid, now) != 0) return DINIT_STEP_ERROR;
        return DINIT_STEP_PROGRESS;
    }
    if (s->phase == DINIT_RUNNING) {
        uint32_t state = 0, has_exit = 0; int32_t code = 0;
        int r = k->status(k->ctx, s->pid, &state, &code, &has_exit);
        /* Missing status is ambiguous: a second manager may have reaped it.
         * Do not restart on an unverified observation. */
        if (r == NOT_FOUND || r == AGAIN) return DINIT_STEP_IDLE;
        if (r != 0) return DINIT_STEP_ERROR;
        if (state == 1 || state == 2) return DINIT_STEP_IDLE;
        if (state != 3 || !has_exit) return DINIT_STEP_ERROR;
        int32_t reaped = 0;
        r = k->reap(k->ctx, c->name, c->name_len, s->pid, &reaped);
        if (r == NOT_FOUND || r == AGAIN) return DINIT_STEP_IDLE;
        if (r != 0 || reaped != code) return DINIT_STEP_ERROR;
        dinit_process_exited(s, s->pid, reaped, now);
        return DINIT_STEP_PROGRESS;
    }
    struct dinit_snapshot snap = {0}; char path[256];
    int r = k->snapshot(k->ctx, c->name, c->name_len, &snap, path, sizeof(path));
    if (r != 0 && r != NOT_FOUND) return DINIT_STEP_ERROR;
    enum dinit_action action = dinit_reconcile(s, r == 0, &snap, now);
    if (action == DINIT_CONFLICT) return DINIT_STEP_CONFLICT;
    if (action == DINIT_EXHAUSTED) return DINIT_STEP_EXHAUSTED;
    if (action == DINIT_ADOPT) return DINIT_STEP_PROGRESS;
    if (action != DINIT_START) return DINIT_STEP_IDLE;
    /* Without image/authority metadata a recovered zombie cannot be safely
     * treated as this configured service. Do not erase it or start over it. */
    uint32_t zombie_pid = 0; int32_t zombie_code = 0;
    r = k->zombie(k->ctx, c->name, c->name_len, &zombie_pid, &zombie_code);
    if (r == 0) return DINIT_STEP_CONFLICT;
    if (r != NOT_FOUND) return DINIT_STEP_ERROR;
    /* The current kernel worker hardcodes UID 0. Do not launch an image
     * under a different identity than the policy requires. */
    if (s->desired.uid != 0) return DINIT_STEP_ERROR;
    long token = k->start(k->ctx, c->name, c->name_len, s->desired.path, s->desired.path_len, s->desired.caps);
    if (token == AGAIN) return DINIT_STEP_IDLE;
    if (token <= 0) return DINIT_STEP_ERROR;
    return dinit_start_submitted(s, (uint64_t)token, now) == 0 ? DINIT_STEP_PROGRESS : DINIT_STEP_ERROR;
}
