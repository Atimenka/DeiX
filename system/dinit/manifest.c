#include "manifest.h"

enum { INVALID=-22, TOO_MANY=-75, DUPLICATE=-17, NOT_FOUND=-2 };
enum { NAME=1, SPAWN=2, DEPS=4, RESTART=8, DEADLINE=16 };
static int space(unsigned char c) { return c==' ' || c=='\t' || c=='\r' || c=='\n'; }
static unsigned char lower(unsigned char c) { return c>='A' && c<='Z' ? (unsigned char)(c+('a'-'A')) : c; }
static struct dinit_manifest_slice trim(const unsigned char *b, size_t start, size_t end) {
    while (start<end && space(b[start])) ++start;
    while (end>start && space(b[end-1])) --end;
    return (struct dinit_manifest_slice){(uint16_t)start,(uint16_t)(end-start)};
}
static int equals_ci(const unsigned char *b, struct dinit_manifest_slice s, const char *word) {
    size_t i=0; while (i<s.length && word[i] && lower(b[s.offset+i])==(unsigned char)word[i]) ++i;
    return i==s.length && word[i]==0;
}
static int same(const unsigned char *b, struct dinit_manifest_slice a, struct dinit_manifest_slice c) {
    if (a.length!=c.length) return 0;
    for (size_t i=0;i<a.length;++i) if (b[a.offset+i]!=b[c.offset+i]) return 0;
    return 1;
}
static int readable(const unsigned char *b, struct dinit_manifest_slice s) {
    for (size_t i=0;i<s.length;++i) if ((b[s.offset+i]<32 && b[s.offset+i]!='\t') || b[s.offset+i]==127) return 0;
    return 1;
}
static int decimal(const unsigned char *b, struct dinit_manifest_slice s, uint64_t *out) {
    if (!s.length) return INVALID;
    uint64_t value=0;
    for (size_t i=0;i<s.length;++i) {
        unsigned c=b[s.offset+i]; if (c<'0' || c>'9') return INVALID;
        unsigned d=c-'0'; if (value>(UINT64_MAX-d)/10) return TOO_MANY;
        value=value*10+d;
    }
    *out=value; return 0;
}
static int finish_service(const unsigned char *b, struct dinit_manifest *out, size_t current) {
    if (current==DINIT_MANIFEST_MAX_SERVICES) return 0;
    struct dinit_manifest_service *s=&out->services[current];
    if (!s->name.length || !s->spawn.length) return INVALID;
    for (size_t i=0;i<current;++i) if (same(b,s->name,out->services[i].name)) return DUPLICATE;
    return 0;
}
int dinit_manifest_parse(const unsigned char *b, size_t len, struct dinit_manifest *out) {
    if (!b || !out || len>DINIT_MANIFEST_MAX_BYTES) return INVALID;
    out->count=0; out->input_len=len;
    size_t current=DINIT_MANIFEST_MAX_SERVICES, pos=0;
    while (pos<len) {
        size_t start=pos; while (pos<len && b[pos]!='\n') ++pos;
        struct dinit_manifest_slice line=trim(b,start,pos); if (pos<len) ++pos;
        if (!line.length) continue;
        size_t end=(size_t)line.offset+line.length;
        if (b[line.offset]=='[' && b[end-1]==']') {
            int r=finish_service(b,out,current); if (r) return r;
            struct dinit_manifest_slice section=trim(b,(size_t)line.offset+1,end-1);
            current=DINIT_MANIFEST_MAX_SERVICES;
            if (equals_ci(b,section,"service")) {
                if (out->count==DINIT_MANIFEST_MAX_SERVICES) return TOO_MANY;
                current=out->count++;
                out->services[current]=(struct dinit_manifest_service){.deadline_ms=5000,.restart=DINIT_MANIFEST_NEVER};
            }
            continue;
        }
        if (current==DINIT_MANIFEST_MAX_SERVICES) continue;
        size_t sep=line.offset; while (sep<end && b[sep]!='=') ++sep;
        if (sep==end) continue;
        struct dinit_manifest_slice key=trim(b,line.offset,sep), value=trim(b,sep+1,end);
        unsigned which=equals_ci(b,key,"name") ? NAME : equals_ci(b,key,"spawn") ? SPAWN :
            equals_ci(b,key,"deps") ? DEPS : equals_ci(b,key,"restart") ? RESTART :
            equals_ci(b,key,"deadline_ms") ? DEADLINE : 0;
        if (!which) continue;
        struct dinit_manifest_service *s=&out->services[current];
        if (s->seen & which) return DUPLICATE;
        s->seen |= (uint8_t)which;
        if (!readable(b,value)) return INVALID;
        if (which==NAME) { if (!value.length || value.length>DINIT_GRAPH_NAME_MAX) return INVALID; s->name=value; }
        else if (which==SPAWN) { if (!value.length || value.length>256) return INVALID; s->spawn=value; }
        else if (which==RESTART) {
            if (equals_ci(b,value,"never")) s->restart=DINIT_MANIFEST_NEVER;
            else if (equals_ci(b,value,"always")) s->restart=DINIT_MANIFEST_ALWAYS;
            else if (equals_ci(b,value,"on-fail") || equals_ci(b,value,"onfail")) s->restart=DINIT_MANIFEST_ON_FAIL;
            else return INVALID;
        } else if (which==DEADLINE) { int r=decimal(b,value,&s->deadline_ms); if (r) return r; }
        else {
            size_t i=value.offset, stop=(size_t)value.offset+value.length;
            while (i<stop) {
                size_t end_dep=i; while (end_dep<stop && b[end_dep]!=',') ++end_dep;
                struct dinit_manifest_slice dep=trim(b,i,end_dep);
                if (dep.length) {
                    if (dep.length>DINIT_GRAPH_NAME_MAX) return INVALID;
                    if (s->dep_count==DINIT_MANIFEST_MAX_DEPS) return TOO_MANY;
                    s->deps[s->dep_count++]=dep;
                }
                i=end_dep<stop ? end_dep+1 : stop;
            }
        }
    }
    int r=finish_service(b,out,current); if (r) return r;
    return out->count ? 0 : INVALID;
}
static int in_bounds(struct dinit_manifest_slice s, size_t len) {
    return (size_t)s.offset<=len && (size_t)s.length<=len-(size_t)s.offset;
}
int dinit_manifest_graph(const unsigned char *b, size_t len, const struct dinit_manifest *m, struct dinit_boot_graph *out) {
    if (!b || !m || !out || len!=m->input_len || len>DINIT_MANIFEST_MAX_BYTES ||
        !m->count || m->count>DINIT_MANIFEST_MAX_SERVICES) return INVALID;
    struct dinit_boot_graph graph; dinit_graph_init(&graph);
    for (size_t i=0;i<m->count;++i) {
        struct dinit_manifest_slice name=m->services[i].name;
        if (!in_bounds(name,len)) return INVALID;
        size_t index; int r=dinit_graph_add(&graph,(const char *)b+name.offset,name.length,&index);
        if (r) return r;
    }
    for (size_t i=0;i<m->count;++i) {
        const struct dinit_manifest_service *s=&m->services[i];
        if (s->dep_count>DINIT_MANIFEST_MAX_DEPS) return INVALID;
        for (size_t d=0;d<s->dep_count;++d) {
            if (!in_bounds(s->deps[d],len) || !s->deps[d].length) return INVALID;
            size_t j=0; while (j<m->count && !same(b,s->deps[d],m->services[j].name)) ++j;
            if (j==m->count) return NOT_FOUND;
            int r=dinit_graph_depend(&graph,i,j); if (r) return r;
        }
    }
    int r=dinit_graph_finalize(&graph); if (r) return r;
    *out=graph; return 0;
}
