#include "init_config.h"
static int space(unsigned char c) { return c == ' ' || c == '\t' || c == '\r'; }
static int eq(const unsigned char *b, struct dinit_slice s, const char *v) {
    size_t i = 0; for (; i < s.length && v[i]; i++) if (b[s.offset+i] != (unsigned char)v[i]) return 0;
    return i == s.length && v[i] == 0;
}
static int same(const unsigned char *b, struct dinit_slice a, struct dinit_slice c) {
    if (a.length != c.length) return 0;
    for (size_t i=0; i<a.length; i++) if (b[a.offset+i] != b[c.offset+i]) return 0;
    return 1;
}
int dinit_parse_init(const unsigned char *b, size_t len, struct dinit_init_config *out) {
    if (!b || !out || len > 8192) return -22;
    out->count = 0;
    unsigned stage = 0; size_t pos = 0;
    while (pos < len) {
        size_t begin=pos; while (pos<len && b[pos]!='\n') pos++;
        size_t end=pos; if (pos<len) pos++;
        while (begin<end && space(b[begin])) begin++;
        if (begin==end || b[begin]=='#') continue;
        if (end-begin>256) return -75;
        struct dinit_slice t[5]; unsigned count=0;
        while (begin<end) {
            while (begin<end && space(b[begin])) begin++;
            if (begin==end || b[begin]=='#') break;
            if (count==5) return -22;
            size_t start=begin;
            while (begin<end && !space(b[begin]) && b[begin]!='#') {
                if (b[begin]<33 || b[begin]>126 || b[begin]=='\'' || b[begin]=='"' || b[begin]=='\\') return -22;
                begin++;
            }
            t[count++]=(struct dinit_slice){(uint16_t)start,(uint16_t)(begin-start)};
        }
        if (!count) continue;
        if (eq(b,t[0],"on")) {
            if (count!=2) return -22;
            if (eq(b,t[1],"early") || eq(b,t[1],"early_boot")) stage=DINIT_STAGE_EARLY;
            else if (eq(b,t[1],"boot")) stage=DINIT_STAGE_BOOT;
            else return -22;
            continue;
        }
        if (!stage || out->count>=DINIT_INIT_MAX_COMMANDS) return -22;
        struct dinit_init_command cmd = {0}; cmd.stage=(uint8_t)stage;
        if (eq(b,t[0],"mount")) {
            if (count!=5 || !(eq(b,t[4],"ro") || eq(b,t[4],"rw"))) return -22;
            cmd.kind=DINIT_INIT_MOUNT;
            for (unsigned i=0;i<4;i++) cmd.args[i]=t[i+1];
        } else if (eq(b,t[0],"service")) {
            if (count!=4 || !(eq(b,t[3],"0") || eq(b,t[3],"1") || eq(b,t[3],"2") || eq(b,t[3],"3"))) return -22;
            cmd.kind=DINIT_INIT_SERVICE;
            for (unsigned i=0;i<3;i++) cmd.args[i]=t[i+1];
            for (size_t i=0;i<out->count;i++) if (out->commands[i].kind == DINIT_INIT_SERVICE && same(b,out->commands[i].args[0],t[1])) return -17;
        } else return -22;
        out->commands[out->count++]=cmd;
    }
    return 0;
}
