#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../system/dinit/session.h"
struct mock { unsigned char bytes[DINIT_SESSION_WIRE_SIZE]; int result; unsigned calls; };
static int read_mock(void *p, unsigned char *out) {
    struct mock *m=p; ++m->calls;
    if (m->result) return m->result;
    memcpy(out,m->bytes,sizeof(m->bytes)); return 0;
}
static void record(struct mock *m, const unsigned char *name,size_t n) {
    memset(m,0,sizeof(*m)); m->bytes[0]=0xe8; m->bytes[1]=3; m->bytes[4]=(unsigned char)n;
    m->bytes[8]=0x11; m->bytes[15]=0x80;
    if (n<=32) memcpy(m->bytes+16,name,n);
}
static void reject(struct dinit_session_io *io) {
    struct dinit_session out,before; memset(&out,0xa5,sizeof(out)); memcpy(&before,&out,sizeof(out));
    assert(dinit_session_read(io,&out)==-5); assert(!memcmp(&out,&before,sizeof(out)));
}
int main(void) {
    struct mock m; struct dinit_session_io io={&m,read_mock};
    struct dinit_session out,before; memset(&out,0xa5,sizeof(out)); memcpy(&before,&out,sizeof(out));
    assert(dinit_session_read(0,&out)==-22 && dinit_session_read(&io,0)==-22);
    struct dinit_session_io invalid={0}; assert(dinit_session_read(&invalid,&out)==-22);
    record(&m,(const unsigned char *)"alice",5);
    m.result=-1; assert(dinit_session_read(&io,&out)==-1 && !memcmp(&out,&before,sizeof(out)));
    m.result=-2; assert(dinit_session_read(&io,&out)==-2 && !memcmp(&out,&before,sizeof(out)));
    m.result=-75; assert(dinit_session_read(&io,&out)==-75 && !memcmp(&out,&before,sizeof(out)));
    m.result=1; assert(dinit_session_read(&io,&out)==-5 && !memcmp(&out,&before,sizeof(out)));
    m.result=0; assert(!dinit_session_read(&io,&out));
    assert(out.uid==1000 && out.login_ms==UINT64_C(0x8000000000000011) && out.name_len==5 && !memcmp(out.name,"alice",5));
    for (size_t i=5;i<sizeof(out.name);++i) assert(!out.name[i]);
    static const unsigned char valid[]={0x24,0xc2,0x80,0xe0,0xa0,0x80,0xed,0x9f,0xbf,0xf0,0x90,0x80,0x80,0xf4,0x8f,0xbf,0xbf};
    record(&m,valid,sizeof(valid)); assert(!dinit_session_read(&io,&out) && out.name_len==sizeof(valid));
    unsigned char name[32]; memset(name,'x',sizeof(name)); record(&m,name,sizeof(name)); assert(!dinit_session_read(&io,&out) && out.name_len==32);
    record(&m,name,0); reject(&io);
    record(&m,name,33); reject(&io);
    record(&m,name,1); m.bytes[5]=1; reject(&io);
    record(&m,name,1); m.bytes[47]=1; reject(&io);
    static const struct { unsigned char b[4]; size_t n; } bad[]={
        {{0x80},1}, {{0xc0,0x80},2}, {{0xc2},1}, {{0xc2,0x7f},2},
        {{0xe0,0x9f,0xbf},3}, {{0xed,0xa0,0x80},3}, {{0xe1,0x80},2},
        {{0xf0,0x8f,0xbf,0xbf},4}, {{0xf4,0x90,0x80,0x80},4},
        {{0xf5,0x80,0x80,0x80},4}, {{0xf1,0x80,0x80},3}, {{0xff},1}
    };
    for (size_t i=0;i<sizeof(bad)/sizeof(bad[0]);++i) { record(&m,bad[i].b,bad[i].n); reject(&io); }
    puts("dinit session snapshot decoding: OK");
}
