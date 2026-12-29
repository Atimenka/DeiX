#include "manifest_plan.h"

enum { INVALID=-22, LIMIT=-75, UNSUPPORTED=-95 };
static int bounds(struct dinit_manifest_slice s, size_t len) {
    return (size_t)s.offset<=len && (size_t)s.length<=len-(size_t)s.offset;
}
static int prefix(const unsigned char *b,size_t len,const char *p) {
    size_t i=0; while (p[i]) { if (i>=len || b[i]!=(unsigned char)p[i]) return 0; ++i; } return 1;
}
static int safe_path(const unsigned char *p,size_t n) {
    int allowed=prefix(p,n,"/system/services/");
#ifdef DEIX_DINIT_TEST_IMAGES
    allowed=allowed || prefix(p,n,"/system/tests/");
#endif
    if (!allowed || n>256 || n<5 || p[n-4]!='.' || p[n-3]!='e' || p[n-2]!='l' || p[n-1]!='f') return 0;
    size_t start=1;
    for (size_t i=1;i<=n;++i) {
        if (i<n && (p[i]<32 || p[i]==127 || p[i]=='\\')) return 0;
        if (i==n || p[i]=='/') {
            size_t c=i-start;
            if (!c || (c==1 && p[start]=='.') || (c==2 && p[start]=='.' && p[start+1]=='.')) return 0;
            start=i+1;
        }
    }
    return 1;
}
int dinit_manifest_plan(const unsigned char *b,size_t len,const struct dinit_manifest *m,
                        struct dinit_boot_graph *out,struct dinit_controller *controllers,size_t capacity) {
    if (!b || !m || !out || !controllers || m->count>capacity || m->count>DINIT_MANIFEST_MAX_SERVICES) return INVALID;
    struct dinit_boot_graph graph;
    int r=dinit_manifest_graph(b,len,m,&graph); if (r) return r;
    struct dinit_controller staged[DINIT_MANIFEST_MAX_SERVICES];
    for (size_t i=0;i<m->count;++i) {
        const struct dinit_manifest_service *s=&m->services[i];
        if (!bounds(s->spawn,len) || s->spawn.length<=4) return INVALID;
        const unsigned char *spec=b+s->spawn.offset;
        if (!prefix(spec,s->spawn.length,"elf:") && !prefix(spec,s->spawn.length,"cmd:")) return UNSUPPORTED;
        const unsigned char *path=spec+4; size_t path_len=s->spawn.length-4;
        if (!safe_path(path,path_len)) return UNSUPPORTED;
        enum dinit_restart_policy policy;
        if (s->restart==DINIT_MANIFEST_NEVER) policy=DINIT_NEVER;
        else if (s->restart==DINIT_MANIFEST_ALWAYS) policy=DINIT_ALWAYS;
        else if (s->restart==DINIT_MANIFEST_ON_FAIL) policy=DINIT_ON_FAILURE;
        else return INVALID;
        if (!bounds(s->name,len) || !s->name.length) return INVALID;
        staged[i]=(struct dinit_controller){.name=(const char *)b+s->name.offset,.name_len=s->name.length,
            .service={.desired={(const char *)path,path_len,0,0},.policy=policy,.max_failures=5}};
    }
    *out=graph;
    for (size_t i=0;i<m->count;++i) controllers[i]=staged[i];
    return 0;
}
