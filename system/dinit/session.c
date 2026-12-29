#include "session.h"
enum { INVALID=-22, MALFORMED=-5 };
static uint32_t le32(const unsigned char *p) {
    return (uint32_t)p[0] | (uint32_t)p[1]<<8 | (uint32_t)p[2]<<16 | (uint32_t)p[3]<<24;
}
static uint64_t le64(const unsigned char *p) {
    return (uint64_t)le32(p) | (uint64_t)le32(p+4)<<32;
}
/* Reject overlong forms, surrogates, out-of-range codepoints and truncated
 * sequences. ASCII control characters remain possible and must be escaped. */
static int valid_utf8(const unsigned char *p,size_t len) {
    size_t i=0;
    while (i<len) {
        unsigned x=p[i++];
        if (x<0x80) continue;
        unsigned n, min=0x80, max=0xbf;
        if (x>=0xc2 && x<=0xdf) n=1;
        else if (x>=0xe0 && x<=0xef) { n=2; if (x==0xe0) min=0xa0; if (x==0xed) max=0x9f; }
        else if (x>=0xf0 && x<=0xf4) { n=3; if (x==0xf0) min=0x90; if (x==0xf4) max=0x8f; }
        else return 0;
        if (n>len-i || p[i]<min || p[i]>max) return 0;
        ++i;
        for (unsigned j=1;j<n;++j,++i) if (p[i]<0x80 || p[i]>0xbf) return 0;
    }
    return 1;
}
int dinit_session_read(const struct dinit_session_io *io,struct dinit_session *out) {
    if (!io || !io->read || !out) return INVALID;
    unsigned char record[DINIT_SESSION_WIRE_SIZE]={0};
    int rc=io->read(io->ctx,record); if (rc) return rc<0 ? rc : MALFORMED;
    uint32_t len=le32(record+4);
    if (!len || len>DINIT_SESSION_NAME_MAX || !valid_utf8(record+16,len)) return MALFORMED;
    for (size_t i=len;i<DINIT_SESSION_NAME_MAX;++i) if (record[16+i]) return MALFORMED;
    struct dinit_session value={.uid=le32(record),.login_ms=le64(record+8),.name_len=len};
    for (size_t i=0;i<len;++i) value.name[i]=record[16+i];
    *out=value; return 0;
}
