#include "reconcile.h"

static int same_identity(const struct dinit_identity *a, const struct dinit_identity *b) {
    if (!a->path || !b->path || a->path_len == 0 || a->path_len > 256 ||
        a->path_len != b->path_len || a->uid != b->uid || a->caps != b->caps) return 0;
    for (size_t i = 0; i < a->path_len; i++) if (a->path[i] != b->path[i]) return 0;
    return 1;
}
static uint64_t add_saturating(uint64_t a, uint64_t b) {
    return UINT64_MAX - a < b ? UINT64_MAX : a + b;
}
static void failure(struct dinit_service *s, uint64_t now) {
    if (s->failures != UINT32_MAX) s->failures++;
    s->pid = 0;
    s->token = 0;
    if (s->policy == DINIT_NEVER || !s->max_failures || s->failures >= s->max_failures) { s->phase = DINIT_FAILED; return; }
    /* Match the existing supervisor's first crash delay of 1000ms. */
    uint64_t delay = 1000;
    for (uint32_t i = 1; i < s->failures && delay < 10000; i++) delay = delay > 5000 ? 10000 : delay * 2;
    s->retry_at = add_saturating(now, delay);
    s->phase = DINIT_BACKOFF;
}
enum dinit_action dinit_reconcile(struct dinit_service *s, int exists, const struct dinit_snapshot *snap, uint64_t now) {
    if (!s || !s->desired.path || !s->desired.path_len || s->desired.path_len > 256) return DINIT_CONFLICT;
    if (s->phase == DINIT_START_PENDING) return DINIT_WAIT;
    if (s->phase == DINIT_FAILED) return DINIT_EXHAUSTED;
    if (s->phase == DINIT_EXITED) return DINIT_WAIT;
    if (exists < 0) return DINIT_WAIT;
    if (exists) {
        if (!snap || !snap->pid || (snap->state != 1 && snap->state != 2) || !same_identity(&s->desired, &snap->identity)) return DINIT_CONFLICT;
        if ((s->phase == DINIT_RUNNING || s->phase == DINIT_VERIFY_CONFLICT) && s->pid != snap->pid) return DINIT_CONFLICT;
        if (s->phase != DINIT_RUNNING) { s->started_at = now; s->pid = snap->pid; s->phase = DINIT_RUNNING; return DINIT_ADOPT; }
        return DINIT_WAIT;
    }
    /* EEXIST followed by an absent live snapshot may indicate an unreaped
     * zombie or a race. Do not loop submitting requests or assume failure. */
    if (s->phase == DINIT_VERIFY_CONFLICT) return DINIT_CONFLICT;
    /* Never interpret a lookup race as an exit: explicit exit/status required. */
    if (s->phase == DINIT_RUNNING) return DINIT_WAIT;
    if (s->phase == DINIT_BACKOFF && now < s->retry_at) return DINIT_WAIT;
    return DINIT_START;
}
int dinit_start_submitted(struct dinit_service *s, uint64_t token, uint64_t now) {
    if (!s || !token || (s->phase != DINIT_IDLE && s->phase != DINIT_BACKOFF) ||
        (s->phase == DINIT_BACKOFF && now < s->retry_at)) return -1;
    s->token = token; s->phase = DINIT_START_PENDING; return 0;
}
int dinit_start_result(struct dinit_service *s, uint64_t token, int status, uint32_t pid, uint64_t now) {
    if (!s || s->phase != DINIT_START_PENDING || !token || token != s->token) return -1;
    s->token = 0;
    if (status == 0 && pid) { s->pid = pid; s->phase = DINIT_RUNNING; s->started_at = now; return 0; }
    /* EEXIST is not proof of identity; reconcile the exact reported PID. */
    if (status == -17) {
        if (!pid) { s->phase = DINIT_FAILED; return -1; }
        s->pid = pid; s->phase = DINIT_VERIFY_CONFLICT; return 0;
    }
    failure(s, now); return 0;
}
void dinit_process_exited(struct dinit_service *s, uint32_t pid, int32_t code, uint64_t now) {
    if (!s || s->phase != DINIT_RUNNING || !pid || s->pid != pid) return;
    if (s->policy == DINIT_NEVER || (code == 0 && s->policy == DINIT_ON_FAILURE)) { s->pid = 0; s->phase = DINIT_EXITED; return; }
    if (now >= s->started_at && now - s->started_at >= 30000) s->failures = 0;
    failure(s, now);
}
