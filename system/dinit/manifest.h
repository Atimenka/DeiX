#ifndef DEIX_DINIT_MANIFEST_H
#define DEIX_DINIT_MANIFEST_H
#include "boot_graph.h"
#include <stddef.h>
#include <stdint.h>
/* Bounded Nano-Core manifest parser and dependency planner. Input must stay
 * immutable and alive while its slices or the resulting graph are in use.
 * This is not a service launcher: proc:/cmd: still need a safe Core protocol.
 * Parse into a separate staging object; on error the output is invalid. */
#define DINIT_MANIFEST_MAX_SERVICES 64
#define DINIT_MANIFEST_MAX_DEPS 16
#define DINIT_MANIFEST_MAX_BYTES 8192
struct dinit_manifest_slice { uint16_t offset, length; };
enum dinit_manifest_restart { DINIT_MANIFEST_NEVER, DINIT_MANIFEST_ALWAYS, DINIT_MANIFEST_ON_FAIL };
struct dinit_manifest_service {
    struct dinit_manifest_slice name, spawn, deps[DINIT_MANIFEST_MAX_DEPS];
    uint64_t deadline_ms;
    uint8_t dep_count, restart, seen;
};
struct dinit_manifest {
    struct dinit_manifest_service services[DINIT_MANIFEST_MAX_SERVICES];
    size_t count, input_len;
};
/* Returns 0 or negative errno; duplicate keys/names, malformed recognized
 * values and size limits fail closed. Unknown sections/keys are ignored like
 * the legacy parser. Defaults: restart=never, deadline_ms=5000. */
int dinit_manifest_parse(const unsigned char *, size_t, struct dinit_manifest *);
/* Transactional: graph is unchanged on invalid/missing dependency or cycle.
 * The graph's name pointers refer to the input buffer (not the manifest). */
int dinit_manifest_graph(const unsigned char *, size_t, const struct dinit_manifest *, struct dinit_boot_graph *);
#endif
