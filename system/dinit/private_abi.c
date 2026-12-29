#include "private_abi.h"
static long call4(unsigned long nr, unsigned long a, unsigned long b, unsigned long c, unsigned long d) {
    register unsigned long r10 __asm__("r10") = d; long result;
    __asm__ volatile("syscall" : "=a"(result) : "a"(nr), "D"(a), "S"(b), "d"(c), "r"(r10) : "rcx", "r11", "memory");
    return result;
}
static long call5(unsigned long nr, unsigned long a, unsigned long b, unsigned long c, unsigned long d, unsigned long e) {
    register unsigned long r10 __asm__("r10") = d;
    register unsigned long r8 __asm__("r8") = e; long result;
    __asm__ volatile("syscall" : "=a"(result) : "a"(nr), "D"(a), "S"(b), "d"(c), "r"(r10), "r"(r8) : "rcx", "r11", "memory");
    return result;
}
struct abi_snapshot { uint32_t pid, state, uid, path_len; uint64_t caps; char path[256]; };
struct abi_status { uint32_t pid, state; int32_t code; uint32_t has_exit; };
struct abi_result { int32_t status; uint32_t pid; };
struct abi_heartbeat { uint32_t health, has_last; uint64_t last, now; };
struct abi_zombie { uint32_t pid, name_len; int32_t code; uint32_t reserved; char name[128]; };
_Static_assert(sizeof(struct abi_snapshot) == 280, "ABI snapshot layout");
_Static_assert(sizeof(struct abi_status) == 16, "ABI status layout");
_Static_assert(sizeof(struct abi_result) == 8, "ABI result layout");
_Static_assert(sizeof(struct abi_heartbeat) == 24, "ABI heartbeat layout");
_Static_assert(sizeof(struct abi_zombie) == 144, "ABI zombie layout");
static int snapshot(void *ctx, const char *name, size_t len, struct dinit_snapshot *out, char *path, size_t cap) {
    (void)ctx; struct abi_snapshot a;
    long r = call4(0x4458000f, (unsigned long)name, len, (unsigned long)&a, 0);
    if (r != 0) return (int)r;
    if (!a.path_len || a.path_len > cap || a.path_len > sizeof(a.path)) return -75;
    for (size_t i = 0; i < a.path_len; i++) path[i] = a.path[i];
    out->pid = a.pid; out->state = a.state;
    out->identity = (struct dinit_identity){ path, a.path_len, a.uid, a.caps };
    return 0;
}
static int status(void *ctx, uint32_t pid, uint32_t *state, int32_t *code, uint32_t *has) {
    (void)ctx; struct abi_status a;
    long r = call4(0x44580007, pid, (unsigned long)&a, 0, 0);
    if (r != 0) return (int)r;
    if (a.pid != pid) return -5;
    *state = a.state; *code = a.code; *has = a.has_exit; return 0;
}
static int reap(void *ctx, const char *name, size_t len, uint32_t pid, int32_t *code) {
    (void)ctx; return (int)call4(0x44580014, (unsigned long)name, len, pid, (unsigned long)code);
}
static long start(void *ctx, const char *name, size_t len, const char *path, size_t plen, uint64_t caps) {
    (void)ctx;
    if (!caps) return call4(0x44580008, (unsigned long)name, len, (unsigned long)path, plen);
    return call5(0x4458000b, (unsigned long)name, len, (unsigned long)path, plen, caps);
}
static int poll(void *ctx, uint64_t token, int32_t *status_out, uint32_t *pid) {
    (void)ctx; struct abi_result r;
    long ret = call4(0x4458000a, token, (unsigned long)&r, 0, 0);
    if (ret != 0) return (int)ret;
    *status_out = r.status; *pid = r.pid; return 0;
}
static int zombie(void *ctx, const char *name, size_t len, uint32_t *pid, int32_t *code) {
    (void)ctx; uint32_t cursor=0;
    /* The current process table has 32 entries; bounded even during churn. */
    for (unsigned i=0;i<64;++i) {
        struct abi_zombie z;
        long r=call4(0x44580015,cursor,(unsigned long)&z,0,0);
        if (r!=0) return (int)r;
        if (z.pid<=cursor || !z.name_len || z.name_len>sizeof(z.name) || z.reserved) return -5;
        cursor=z.pid;
        if (z.name_len==len) {
            size_t j=0; while (j<len && z.name[j]==name[j]) ++j;
            if (j==len) { *pid=z.pid; *code=z.code; return 0; }
        }
    }
    return -11;
}
static int observe(void *ctx, uint32_t pid, uint64_t timeout, uint32_t *health) {
    (void)ctx; struct abi_heartbeat result;
    long r=call4(0x44580016,pid,timeout,(unsigned long)&result,0);
    if (r!=0) return (int)r;
    *health=result.health; return 0;
}
static long stop(void *ctx, const char *name, size_t len, uint32_t pid) {
    (void)ctx; return call4(0x44580009,(unsigned long)name,len,pid,0);
}
static int64_t generation(void *ctx) { (void)ctx; return call4(0x44580011, 0, 0, 0, 0); }
static int64_t config_read(void *ctx, void *out, size_t offset, size_t len, uint64_t gen) {
    (void)ctx; return call4(0x44580012, (unsigned long)out, offset, len, gen);
}
static int64_t manifest_generation(void *ctx) { (void)ctx; return call4(0x44580018, 0, 0, 0, 0); }
static int64_t manifest_read(void *ctx, void *out, size_t offset, size_t len, uint64_t gen) {
    (void)ctx; return call4(0x44580019, (unsigned long)out, offset, len, gen);
}
void dinit_private_kernel(struct dinit_kernel *out) {
    *out = (struct dinit_kernel){ 0, snapshot, status, reap, start, poll, zombie };
}
void dinit_private_config_io(struct dinit_config_io *out) {
    *out = (struct dinit_config_io){ 0, generation, config_read };
}
void dinit_private_manifest_io(struct dinit_config_io *out) {
    *out = (struct dinit_config_io){ 0, manifest_generation, manifest_read };
}
void dinit_private_monitor_io(struct dinit_monitor_io *out) {
    *out = (struct dinit_monitor_io){ 0, observe, stop };
}
static int session_read(void *ctx,unsigned char out[DINIT_SESSION_WIRE_SIZE]) {
    (void)ctx; return (int)call4(0x44580013,(unsigned long)out,0,0,0);
}
void dinit_private_session_io(struct dinit_session_io *out) {
    *out=(struct dinit_session_io){0,session_read};
}
int64_t dinit_private_time_ms(void) { return call4(0x44580010, 0, 0, 0, 0); }
int dinit_private_heartbeat(void) { return (int)call4(0x44580005, 0, 0, 0, 0); }
