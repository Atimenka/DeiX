#ifndef DEIX_DINIT_INIT_CONFIG_H
#define DEIX_DINIT_INIT_CONFIG_H
#include <stddef.h>
#include <stdint.h>
#define DINIT_INIT_MAX_COMMANDS 64
struct dinit_slice { uint16_t offset, length; };
enum dinit_init_kind { DINIT_INIT_MOUNT = 1, DINIT_INIT_SERVICE = 2 };
enum dinit_init_stage { DINIT_STAGE_EARLY = 1, DINIT_STAGE_BOOT = 2 };
struct dinit_init_command { uint8_t kind, stage; struct dinit_slice args[4]; };
struct dinit_init_config { size_t count; struct dinit_init_command commands[DINIT_INIT_MAX_COMMANDS]; };
/* Strict subset of init.deix: reject unsupported/invalid input rather than
 * silently discarding it. Slices refer to the caller's immutable input buffer.
 * Any error invalidates the whole result; use a separate staging object. */
int dinit_parse_init(const unsigned char *bytes, size_t len, struct dinit_init_config *out);
#endif
