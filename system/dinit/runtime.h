#ifndef DEIX_DINIT_RUNTIME_H
#define DEIX_DINIT_RUNTIME_H
#include "boot_supervisor.h"
#include "config.h"
#include "fleet.h"
#include "init_config.h"
#include "manifest_plan.h"
#include "stop.h"

/* Integrated, allocation-free private-ELF supervisor for the supported ELF
 * subset. This is experimental: it is not the system bootstrap or a login
 * gate, does not run proc:/MEX, and does not perform mounts. The object and
 * callback contexts must not move or be accessed concurrently after prepare. */
enum dinit_runtime_phase { DINIT_RUNTIME_EMPTY, DINIT_RUNTIME_BOOT,
    DINIT_RUNTIME_ACTIVE, DINIT_RUNTIME_DEGRADED, DINIT_RUNTIME_SHUTTING_DOWN,
    DINIT_RUNTIME_STOPPED, DINIT_RUNTIME_FAULT };
enum dinit_runtime_result { DINIT_RUNTIME_ERROR=-1, DINIT_RUNTIME_IDLE=0,
    DINIT_RUNTIME_PROGRESS=1, DINIT_RUNTIME_BOOTED=2, DINIT_RUNTIME_BOOT_FAILED=3,
    DINIT_RUNTIME_SERVICE_CONFLICT=4, DINIT_RUNTIME_SERVICE_EXHAUSTED=5,
    DINIT_RUNTIME_SERVICE_UNCERTAIN=6, DINIT_RUNTIME_WAIT_DEPENDENCY=7,
    DINIT_RUNTIME_SHUTDOWN_COMPLETE=8 };
struct dinit_runtime_options {
    /* Trusted policy is bound to a unique exact name and exact image path,
     * independent of manifest order. Byte strings need not be NUL-terminated. */
    const char *name, *image_path;
    size_t name_len, image_path_len;
    /* Explicitly authorized grant, never inferred from manifest text. */
    uint64_t caps;
    uint32_t max_failures;
    int monitor_heartbeat;
};
struct dinit_runtime {
    enum dinit_runtime_phase phase;
    unsigned char config_bytes[8192], manifest_bytes[DINIT_MANIFEST_MAX_BYTES];
    size_t config_len, manifest_len;
    uint64_t config_generation, manifest_generation;
    struct dinit_init_config init;
    struct dinit_manifest manifest;
    struct dinit_boot_graph graph;
    struct dinit_controller controllers[DINIT_MANIFEST_MAX_SERVICES];
    struct dinit_monitor monitors[DINIT_MANIFEST_MAX_SERVICES];
    struct dinit_fleet_entry entries[DINIT_MANIFEST_MAX_SERVICES];
    struct dinit_boot_supervisor boot;
    struct dinit_fleet fleet;
    struct dinit_stop stopping;
    uint64_t shutdown_remaining, last_now;
    size_t shutdown_index;
    int have_time;
};
/* Initialize a zero-initialized object. The snapshot is copied from config_io;
 * manifest and options are copied/consumed during this call. Unsupported init
 * service commands and forbidden mounts fail closed. Mount checks do not mount
 * or attest devices. On error phase becomes FAULT and no services are started. */
int dinit_runtime_prepare(struct dinit_runtime *, const struct dinit_config_io *,
    const unsigned char *manifest, size_t manifest_len,
    const struct dinit_runtime_options *, size_t options_count);
/* Read versioned snapshots and check both generations again after planning;
 * assuming monotonic non-reused generations, success means they were current
 * simultaneously at some instant. Retries are bounded; persistent changes
 * fail closed before any service starts. Source updates themselves are not an
 * atomic pair, and no live reload/application is performed by this function. */
int dinit_runtime_prepare_snapshots(struct dinit_runtime *, const struct dinit_config_io *init_io,
    const struct dinit_config_io *manifest_io, const struct dinit_runtime_options *, size_t options_count);
/* Experimental, single-owner live policy update. scratch must be a distinct,
 * zero-initialized, non-overlapping runtime, and all input/callback storage must
 * remain immutable and disjoint from both runtimes. Nothing may step, inspect,
 * or mutate either runtime concurrently or re-enter from the callbacks.
 *
 * A prepared snapshot pair is validated in scratch first. Only a fully running
 * fleet with no in-flight requests is eligible. Same-length manifest changes
 * that preserve service order, name/path offsets and identities, capabilities,
 * dependency graph and monitor enablement can change restart policy, failure
 * limits and heartbeat deadlines. Init bytes must be unchanged. Any other
 * valid change returns -95 (restart/reconciliation required); busy state returns
 * -16. Read/validation errors propagate. On any error the active runtime is
 * untouched, although scratch is consumed and must be reset by the caller.
 * Both sources must be the same monotonic, non-reusing generation domains as
 * used during preparation; a generation older than the active one returns
 * -116, as does changed manifest content under an unchanged generation.
 * Success preserves live process IDs, restart history and graph state;
 * updates generations and the owned manifest bytes. It makes no kernel calls
 * and does not establish readiness or atomicity of separately updated files. */
int dinit_runtime_reload(struct dinit_runtime *active, struct dinit_runtime *scratch,
    const struct dinit_config_io *init_io, const struct dinit_config_io *manifest_io,
    const struct dinit_runtime_options *, size_t options_count);
/* One bounded nonblocking step. *service_index is SIZE_MAX for boot-wide
 * events; fleet and shutdown events identify the entry when one was observed.
 * A service event is local, not an assertion about global health. */
enum dinit_runtime_result dinit_runtime_step(struct dinit_runtime *, const struct dinit_kernel *,
    const struct dinit_monitor_io *, uint64_t now, size_t *service_index);
/* Only an ACTIVE, fully Running fleet without in-flight monitor requests can be
 * shut down. Stops are issued in reverse dependency order. Other states need
 * explicit recovery; this function never cancels an in-flight start. */
int dinit_runtime_shutdown(struct dinit_runtime *);

/* In-process, read-only diagnostic views of the prototype, not a stable wire
 * format, authorization boundary, kernel process query or readiness check.
 * The single owner must not step/reload/mutate the runtime during a call or
 * between header and service calls if it needs one coherent view. Names are
 * copied as length-delimited untrusted bytes; escape them before displaying.
 * No kernel calls, allocations or raw request tokens are exposed. Empty and
 * faulted runtimes have no inspectable services and report zero generations
 * and time, even after partial prepare or a later fault. Output must not
 * overlap the runtime. Errors leave output unchanged. */
enum dinit_status_flags {
    DINIT_STATUS_START_PENDING=1u<<0,
    DINIT_STATUS_MONITOR_ENABLED=1u<<1,
    DINIT_STATUS_MONITOR_STOP_PENDING=1u<<2,
    DINIT_STATUS_MONITOR_UNCERTAIN=1u<<3,
    DINIT_STATUS_SHUTDOWN_SELECTED=1u<<4,
    DINIT_STATUS_SHUTDOWN_STOP_PENDING=1u<<5,
    DINIT_STATUS_SHUTDOWN_UNCERTAIN=1u<<6,
    DINIT_STATUS_SHUTDOWN_CHECKING_EXIT=1u<<7
};
struct dinit_runtime_status {
    enum dinit_runtime_phase phase;
    size_t count;
    uint64_t config_generation, manifest_generation, last_now;
    int have_time;
};
struct dinit_runtime_service_status {
    char name[DINIT_GRAPH_NAME_MAX];
    size_t name_len;
    enum dinit_phase phase;
    enum dinit_restart_policy policy;
    enum dinit_graph_state boot_state; /* Historical boot result, not readiness. */
    uint32_t pid, failures, max_failures, flags;
    uint64_t retry_at, heartbeat_timeout_ms, dependencies;
};
int dinit_runtime_get_status(const struct dinit_runtime *, struct dinit_runtime_status *);
/* -2 means index out of range, -22 invalid state/arguments. */
int dinit_runtime_get_service_status(const struct dinit_runtime *, size_t index,
                                     struct dinit_runtime_service_status *);
#endif
