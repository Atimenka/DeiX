#ifndef DEIX_DINIT_RECONCILE_H
#define DEIX_DINIT_RECONCILE_H
#include <stdint.h>
#include <stddef.h>

/* Standalone userspace policy prototype. This is not yet wired into boot. */
struct dinit_identity { const char *path; size_t path_len; uint32_t uid; uint64_t caps; };
struct dinit_snapshot { struct dinit_identity identity; uint32_t pid; uint32_t state; };
enum dinit_action { DINIT_WAIT, DINIT_START, DINIT_ADOPT, DINIT_CONFLICT, DINIT_EXHAUSTED };
enum dinit_phase { DINIT_IDLE, DINIT_START_PENDING, DINIT_RUNNING, DINIT_BACKOFF, DINIT_FAILED, DINIT_EXITED, DINIT_VERIFY_CONFLICT };
enum dinit_restart_policy { DINIT_ON_FAILURE, DINIT_ALWAYS, DINIT_UNLESS_STOPPED, DINIT_NEVER };
struct dinit_service {
    struct dinit_identity desired;
    enum dinit_phase phase;
    enum dinit_restart_policy policy;
    uint32_t pid;
    uint64_t token, started_at, retry_at;
    uint32_t failures, max_failures;
};
/* exists is 1 only for a successful identity snapshot; 0 for ENOENT;
   negative for all other errors. Uncertain observations never cause starts. */
enum dinit_action dinit_reconcile(struct dinit_service *, int exists, const struct dinit_snapshot *, uint64_t now);
int dinit_start_submitted(struct dinit_service *, uint64_t token, uint64_t now);
int dinit_start_result(struct dinit_service *, uint64_t token, int status, uint32_t pid, uint64_t now);
void dinit_process_exited(struct dinit_service *, uint32_t pid, int32_t code, uint64_t now);
#endif
