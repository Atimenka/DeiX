#ifndef DEIX_DINIT_CONFIG_H
#define DEIX_DINIT_CONFIG_H
#include <stddef.h>
#include <stdint.h>
/* Consistent snapshot transport. `read` must implement ABI 0x44580012;
 * length <= 1024, offset and generation are always validated by the kernel.
 * On ANY error the output must be treated as invalid, even if bytes were
 * written; only success commits length and generation. */
struct dinit_config_io {
    void *ctx;
    int64_t (*generation)(void *);
    int64_t (*read)(void *, void *, size_t offset, size_t length, uint64_t generation);
};
int dinit_config_read(const struct dinit_config_io *, unsigned char *, size_t capacity,
                      size_t *length, uint64_t *generation);
#endif
