#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "../system/dinit/dependency.h"
struct mock { int rc; uint32_t state,has; unsigned calls; };
static int status(void *v,uint32_t pid,uint32_t *state,int32_t *code,uint32_t *has) {
    struct mock *m=v; assert(pid==42); ++m->calls; *state=m->state; *code=0; *has=m->has; return m->rc;
}
int main(void) {
    struct dinit_boot_graph g; dinit_graph_init(&g); char names[64][4];
    for (size_t i=0;i<64;++i) {
        names[i][0]='n'; names[i][1]=(char)('0'+i/10); names[i][2]=(char)('0'+i%10); names[i][3]=0;
        size_t index; assert(!dinit_graph_add(&g,names[i],3,&index) && index==i);
    }
    assert(!dinit_graph_depend(&g,1,0) && !dinit_graph_depend(&g,2,0) &&
        !dinit_graph_depend(&g,63,1) && !dinit_graph_depend(&g,63,2) && !dinit_graph_depend(&g,62,63));
    assert(!dinit_graph_finalize(&g)); uint64_t mask=UINT64_MAX;
    assert(!dinit_dependency_ancestors(&g,0,&mask) && mask==0);
    assert(!dinit_dependency_ancestors(&g,63,&mask) && mask==7);
    assert(!dinit_dependency_ancestors(&g,62,&mask) && mask==((UINT64_C(1)<<63)|7));
    assert(!dinit_dependency_ancestors(&g,1,&mask) && mask==1);
    mask=77; assert(dinit_dependency_ancestors(&g,64,&mask)==-1 && mask==77);
    g.nodes[0].dependencies=UINT64_C(1)<<63;
    assert(dinit_dependency_ancestors(&g,63,&mask)==-1 && mask==77); /* self-cycle */
    g.nodes[0].dependencies=0;
    struct dinit_boot_graph small; dinit_graph_init(&small); size_t idx;
    assert(!dinit_graph_add(&small,"a",1,&idx) && !dinit_graph_finalize(&small));
    small.nodes[0].dependencies=2; assert(dinit_dependency_ancestors(&small,0,&mask)==-1 && mask==77);
    struct mock m={.state=2}; struct dinit_kernel k={.ctx=&m,.status=status};
    struct dinit_service s={.phase=DINIT_IDLE,.pid=42};
    assert(!dinit_dependency_observe(&k,&s) && !m.calls);
    s.phase=DINIT_RUNNING; s.pid=0; assert(!dinit_dependency_observe(&k,&s) && !m.calls);
    s.pid=42; assert(dinit_dependency_observe(&k,&s)==1);
    m.rc=-11; assert(!dinit_dependency_observe(&k,&s));
    m.rc=-2; assert(!dinit_dependency_observe(&k,&s));
    m.rc=-5; assert(dinit_dependency_observe(&k,&s)==-1); m.rc=0;
    m.state=1; assert(!dinit_dependency_observe(&k,&s));
    m.state=3; m.has=1; assert(!dinit_dependency_observe(&k,&s));
    m.state=2; m.has=1; assert(dinit_dependency_observe(&k,&s)==-1);
    m.state=1; assert(dinit_dependency_observe(&k,&s)==-1);
    m.state=3; m.has=2; assert(dinit_dependency_observe(&k,&s)==-1);
    m.state=4; m.has=0; assert(dinit_dependency_observe(&k,&s)==-1);
    assert(dinit_dependency_observe(0,&s)==-1 && dinit_dependency_observe(&k,0)==-1);
    puts("dinit dependency observations: OK");
}
