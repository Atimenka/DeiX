#ifndef DEIX_DINIT_SESSION_H
#define DEIX_DINIT_SESSION_H
#include <stddef.h>
#include <stdint.h>

#define DINIT_SESSION_NAME_MAX 32u
#define DINIT_SESSION_WIRE_SIZE 48u
/* An authenticated identity snapshot, not authentication, a session token,
 * a logout signal, readiness, or proof that this identity is still current.
 * The name is length-delimited untrusted UTF-8: escape before displaying. */
struct dinit_session {
    uint32_t uid;
    uint64_t login_ms;
    size_t name_len;
    unsigned char name[DINIT_SESSION_NAME_MAX];
};
struct dinit_session_io {
    void *ctx;
    /* On success fill all 48 bytes and return 0; negative errno on failure. */
    int (*read)(void *ctx, unsigned char out[DINIT_SESSION_WIRE_SIZE]);
};
/* Decode the bounded little-endian kernel record. Reject invalid UTF-8,
 * nonzero padding and invalid length; on any error leave output untouched.
 * io and out must not overlap. The trusted callback and its context must not
 * mutate out or the io object. Returns 0, -22 invalid arguments, -5 malformed record, or the negative errno
 * from read. No allocation. */
int dinit_session_read(const struct dinit_session_io *, struct dinit_session *out);
#endif
