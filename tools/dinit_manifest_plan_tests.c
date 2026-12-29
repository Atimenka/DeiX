#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../system/dinit/manifest_plan.h"
static struct dinit_manifest m;
static struct dinit_boot_graph g;
static struct dinit_controller c[64];
static int plan(const char *s) {
    size_t n=strlen(s); int r=dinit_manifest_parse((const unsigned char *)s,n,&m); if (r) return r;
    return dinit_manifest_plan((const unsigned char *)s,n,&m,&g,c,64);
}
int main(void) {
    static const char text[]="[service]\nname=a\nspawn=cmd:/system/services/a.elf\nrestart=always\n"
        "[service]\nname=b\nspawn=elf:/system/services/b.elf\ndeps=a\nrestart=on-fail\n"
        "[service]\nname=c\nspawn=elf:/system/services/c.elf\n";
    assert(!plan(text) && g.count==3 && g.nodes[1].wave==1);
    assert(c[0].service.policy==DINIT_ALWAYS && c[1].service.policy==DINIT_ON_FAILURE && c[2].service.policy==DINIT_NEVER);
    assert(c[0].service.desired.uid==0 && !c[0].service.desired.caps && c[0].service.max_failures==5);
    assert(c[0].service.desired.path_len==strlen("/system/services/a.elf"));
    assert(!memcmp(c[0].service.desired.path,"/system/services/a.elf",c[0].service.desired.path_len));
    g.count=47; c[0].name_len=42;
    assert(plan("[service]\nname=a\nspawn=proc:nanocore_hb_monitor\n")==-95 && g.count==47 && c[0].name_len==42);
    assert(plan("[service]\nname=a\nspawn=cmd:/system/services/x.mex\n")==-95);
    assert(plan("[service]\nname=a\nspawn=elf:/system/services/../evil.elf\n")==-95);
    assert(plan("[service]\nname=a\nspawn=elf:/system/services//evil.elf\n")==-95);
    assert(plan("[service]\nname=a\nspawn=elf:/system/else.elf\n")==-95);
    assert(plan("[service]\nname=a\nspawn=elf:/system/tests/test.elf\n")==-95);
    assert(!dinit_manifest_parse((const unsigned char *)text,strlen(text),&m));
    assert(dinit_manifest_plan((const unsigned char *)text,strlen(text),&m,&g,c,2)==-22);
    m.services[0].spawn=(struct dinit_manifest_slice){65535, 8};
    assert(dinit_manifest_plan((const unsigned char *)text,strlen(text),&m,&g,c,64)==-22);
    puts("dinit manifest plan: OK");
}
