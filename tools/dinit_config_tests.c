#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../system/dinit/config.h"
struct source { unsigned char bytes[8193]; size_t len; uint64_t gen; int stale_at, calls, churn, fail; };
static int64_t generation(void *v) { return (int64_t)((struct source *)v)->gen; }
static int64_t read_chunk(void *v, void *dst, size_t offset, size_t len, uint64_t generation_id) {
    struct source *s = v; s->calls++;
    if (s->fail) return s->fail;
    if (s->churn || (s->stale_at && s->calls == s->stale_at)) { s->gen++; return -116; }
    if (generation_id != s->gen) return -116;
    size_t n = offset < s->len ? s->len - offset : 0;
    if (n > len) n = len;
    memcpy(dst, s->bytes + (offset < s->len ? offset : s->len), n); return (int64_t)n;
}
int main(void) {
    struct source s = {.len = 8192, .gen = 1};
    unsigned char out[8192]; size_t len = 77; uint64_t gen = 77;
    for (size_t i=0; i<s.len; i++) s.bytes[i]=(unsigned char)i;
    struct dinit_config_io io = {&s,generation,read_chunk};
    assert(dinit_config_read(&io,out,sizeof(out),&len,&gen)==0 && len==8192 && gen==1 && !memcmp(out,s.bytes,len));
    s.calls=0; s.stale_at=2; assert(dinit_config_read(&io,out,sizeof(out),&len,&gen)==0 && gen==2 && len==8192);
    s.calls=0; s.stale_at=0; s.churn=1; assert(dinit_config_read(&io,out,sizeof(out),&len,&gen)==-116 && len==0 && gen==0);
    s.churn=0; s.fail=-2; assert(dinit_config_read(&io,out,sizeof(out),&len,&gen)==-2 && len==0 && gen==0);
    s.fail=0; s.len=8193; assert(dinit_config_read(&io,out,sizeof(out),&len,&gen)==-75 && len==0 && gen==0);
    puts("dinit config snapshot: OK");
}
