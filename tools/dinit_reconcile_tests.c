#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "../system/dinit/reconcile.h"
#define PATH "/system/services/demo.elf"
static struct dinit_service fresh(void) {
    struct dinit_service s = {0};
    s.desired = (struct dinit_identity){ PATH, sizeof(PATH)-1, 0, 4 };
    s.max_failures = 3; return s;
}
int main(void) {
    struct dinit_service s = fresh();
    struct dinit_snapshot snap = { { PATH, sizeof(PATH)-1, 0, 4 }, 42, 2 };
    assert(dinit_reconcile(&s, -5, 0, 0) == DINIT_WAIT);
    assert(dinit_reconcile(&s, 0, 0, 0) == DINIT_START);
    assert(dinit_start_submitted(&s, 9, 0) == 0);
    assert(dinit_reconcile(&s, 0, 0, 0) == DINIT_WAIT);
    assert(dinit_start_result(&s, 8, 0, 42, 0) == -1);
    assert(dinit_start_result(&s, 9, -17, 42, 0) == 0);
    assert(s.phase == DINIT_VERIFY_CONFLICT && s.pid == 42);
    assert(dinit_reconcile(&s, 0, 0, 0) == DINIT_CONFLICT);
    snap.pid = 43; assert(dinit_reconcile(&s, 1, &snap, 0) == DINIT_CONFLICT); snap.pid = 42;
    snap.identity.caps = 5;
    assert(dinit_reconcile(&s, 1, &snap, 0) == DINIT_CONFLICT);
    snap.identity.caps = 4;
    assert(dinit_reconcile(&s, 1, &snap, 0) == DINIT_ADOPT);
    assert(dinit_reconcile(&s, 0, 0, 1) == DINIT_WAIT);
    dinit_process_exited(&s, 99, 1, 1); assert(s.phase == DINIT_RUNNING);
    dinit_process_exited(&s, 42, 1, 1); assert(s.retry_at == 1001);
    assert(dinit_reconcile(&s, 0, 0, 1000) == DINIT_WAIT);
    assert(dinit_start_submitted(&s, 10, 1000) == -1);
    assert(dinit_reconcile(&s, 0, 0, 1001) == DINIT_START);
    assert(dinit_start_submitted(&s, 10, 1001) == 0);
    assert(dinit_start_result(&s, 10, -5, 0, 1001) == 0);
    assert(s.retry_at == 3001);
    assert(dinit_start_submitted(&s, 11, 3001) == 0);
    assert(dinit_start_result(&s, 11, -5, 0, 3001) == 0);
    assert(dinit_reconcile(&s, 0, 0, 4000) == DINIT_EXHAUSTED);
    s = fresh(); s.phase = DINIT_RUNNING; s.pid = 3; s.failures = 2; s.started_at = 100;
    dinit_process_exited(&s, 3, 1, 30100); assert(s.failures == 1);
    s = fresh(); s.phase = DINIT_RUNNING; s.pid = 3;
    dinit_process_exited(&s, 3, 1, UINT64_MAX - 1); assert(s.retry_at == UINT64_MAX);
    s = fresh(); s.phase = DINIT_RUNNING; s.pid = 3;
    dinit_process_exited(&s, 3, 0, 100); assert(s.phase == DINIT_EXITED);
    assert(dinit_reconcile(&s, 0, 0, 1000) == DINIT_WAIT);
    s = fresh(); s.phase = DINIT_RUNNING; s.pid = 3; s.policy = DINIT_ALWAYS;
    dinit_process_exited(&s, 3, 0, 100); assert(s.phase == DINIT_BACKOFF);
    s = fresh(); s.policy = DINIT_NEVER; s.phase = DINIT_RUNNING; s.pid = 3;
    dinit_process_exited(&s, 3, 1, 100); assert(s.phase == DINIT_EXITED);
    assert(dinit_reconcile(&s, 0, 0, 1000) == DINIT_WAIT);
    s = fresh(); assert(dinit_start_submitted(&s, 54, 0) == 0);
    assert(dinit_start_result(&s, 54, -17, 0, 0) == -1 && s.phase == DINIT_FAILED);
    s = fresh(); s.policy = DINIT_NEVER;
    assert(dinit_start_submitted(&s, 55, 0) == 0);
    assert(dinit_start_result(&s, 55, -5, 0, 0) == 0 && s.phase == DINIT_FAILED);
    puts("dinit reconciliation policy: OK");
}
