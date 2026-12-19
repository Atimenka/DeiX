#include "config.h"
#define STALE (-116)
#define MAX_CONFIG 8192u
#define CHUNK 1024u
#define ATTEMPTS 3
int dinit_config_read(const struct dinit_config_io *io, unsigned char *out, size_t cap,
                      size_t *length, uint64_t *generation) {
    if (!io || !io->generation || !io->read || !out || !length || !generation || cap < MAX_CONFIG) return -22;
    *length = 0; *generation = 0;
    for (unsigned attempt = 0; attempt < ATTEMPTS; attempt++) {
        int64_t gen = io->generation(io->ctx);
        if (gen <= 0) return gen < 0 ? (int)gen : -5;
        size_t pos = 0;
        for (;;) {
            unsigned char byte;
            /* The documented snapshot bound is 8192. Probe EOF with a valid
             * writable byte even when exactly MAX_CONFIG bytes were read. */
            size_t remaining = MAX_CONFIG - pos;
            size_t want = remaining < CHUNK ? remaining : CHUNK;
            if (!want) want = 1;
            void *dst = pos == MAX_CONFIG ? (void *)&byte : out + pos;
            int64_t n = io->read(io->ctx, dst, pos, want, (uint64_t)gen);
            if (n == STALE) break;
            if (n < 0) return (int)n;
            if ((uint64_t)n > want || (pos == MAX_CONFIG && n != 0)) return -75;
            if (n == 0) { *length = pos; *generation = (uint64_t)gen; return 0; }
            pos += (size_t)n;
        }
    }
    return STALE;
}
