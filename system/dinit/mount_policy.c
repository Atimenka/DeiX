#include "mount_policy.h"
static int within(struct dinit_slice s,size_t len) {
    return (size_t)s.offset<=len && (size_t)s.length<=len-(size_t)s.offset && s.length>0;
}
static int eq(const unsigned char *b,struct dinit_slice s,const char *v) {
    size_t i=0; while (i<s.length && v[i] && b[s.offset+i]==(unsigned char)v[i]) ++i;
    return i==s.length && !v[i];
}
enum dinit_mount_result dinit_mount_check(const unsigned char *b,size_t len,const struct dinit_init_command *c) {
    if (!b || !c || c->kind!=DINIT_INIT_MOUNT ||
        (c->stage!=DINIT_STAGE_EARLY && c->stage!=DINIT_STAGE_BOOT)) return DINIT_MOUNT_INVALID;
    for (size_t i=0;i<4;++i) if (!within(c->args[i],len)) return DINIT_MOUNT_INVALID;
    struct dinit_slice fs=c->args[0], target=c->args[2], mode=c->args[3];
    int ro=eq(b,mode,"ro"), rw=eq(b,mode,"rw");
    if (!ro && !rw) return DINIT_MOUNT_INVALID;
    if (eq(b,target,"/userdata")) {
        if (ro) return DINIT_MOUNT_USERDATA_MODE;
        if (!eq(b,fs,"ext2")) return DINIT_MOUNT_USERDATA_FS;
    } else if (eq(b,target,"/system")) {
        if (!ro || !eq(b,fs,"erofs")) return DINIT_MOUNT_SYSTEM_POLICY;
    }
    return DINIT_MOUNT_ALLOWED;
}
