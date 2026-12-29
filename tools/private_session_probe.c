/* CI-only: decode the authenticated session through the actual CPL3 ABI. */
#include "../system/dinit/private_abi.h"
void *memcpy(void *dst,const void *src,size_t n) {
    unsigned char *d=dst; const unsigned char *s=src;
    for (size_t i=0;i<n;++i) d[i]=s[i];
    return dst;
}
void *memset(void *dst,int c,size_t n) {
    unsigned char *d=dst; for (size_t i=0;i<n;++i) d[i]=(unsigned char)c;
    return dst;
}
static long call1(unsigned long nr,unsigned long a) {
    long result;
    __asm__ volatile("syscall" : "=a"(result) : "a"(nr), "D"(a) : "rcx", "r11", "memory");
    return result;
}
__attribute__((noreturn)) void _start(void) {
    struct dinit_session_io io; struct dinit_session session={0};
    dinit_private_session_io(&io);
    long code=0;
    if (dinit_session_read(&io,&session) || !session.name_len || session.name_len>32 ||
        (session.uid!=0 && session.uid!=1000) || call1(0x44580013UL,0x100000)!=-14) code=1;
    for (size_t i=session.name_len;!code && i<32;++i) if (session.name[i]) code=2;
    call1(60,code);
    for (;;) __asm__ volatile("ud2");
}
