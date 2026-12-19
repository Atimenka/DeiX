#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../system/dinit/fleet.h"
#define PATH "/system/services/test.elf"
struct mock { int state[2], alive[2], status_error, poll_error, health; unsigned reads[2], starts, reaps, stops; };
static unsigned which(uint32_t pid) { assert(pid==10 || pid==20); return pid==10 ? 0 : 1; }
static int snapshot(void *v, const char *n, size_t len, struct dinit_snapshot *s, char *path, size_t cap) {
    struct mock *m=v; assert(len==1 && (*n=='a' || *n=='b')); unsigned i=(unsigned)(*n-'a');
    if (!m->alive[i]) return -2;
    assert(cap>=sizeof(PATH)); memcpy(path,PATH,sizeof(PATH));
    *s=(struct dinit_snapshot){{path,sizeof(PATH)-1,0,0},i ? 20u : 10u,(uint32_t)m->state[i]}; return 0;
}
static int status(void *v, uint32_t pid, uint32_t *state, int32_t *code, uint32_t *has) {
    struct mock *m=v; unsigned i=which(pid); m->reads[i]++;
    if (m->status_error) return m->status_error;
    if (!m->alive[i]) return -2;
    *state=(uint32_t)m->state[i]; *code=1; *has=m->state[i]==3; return 0;
}
static int reap(void *v,const char *n,size_t len,uint32_t pid,int32_t *code) {
    struct mock *m=v; unsigned i=which(pid); assert(len==1 && *n=='a'+(int)i);
    m->alive[i]=0; m->reaps++; *code=1; return 0;
}
static long start(void *v,const char *n,size_t len,const char *p,size_t plen,uint64_t caps) {
    struct mock *m=v; assert(len==1 && (*n=='a' || *n=='b') && plen==sizeof(PATH)-1 && !memcmp(p,PATH,plen) && !caps);
    m->starts++; return *n=='a' ? 101 : 102;
}
static int poll(void *v,uint64_t token,int32_t *result,uint32_t *pid) {
    struct mock *m=v; assert(token==101 || token==102 || token==202);
    if (m->poll_error) return m->poll_error;
    *result=0; *pid=10; m->alive[0]=1; m->state[0]=2; return 0;
}
static int zombie(void *v,const char *n,size_t len,uint32_t *pid,int32_t *code) {
    (void)v;(void)n;(void)len;(void)pid;(void)code; return -2;
}
static int observe(void *v,uint32_t pid,uint64_t timeout,uint32_t *health) {
    struct mock *m=v; assert(pid==20 && timeout==100); *health=(uint32_t)m->health; return 0;
}
static long stop(void *v,const char *n,size_t len,uint32_t pid) {
    struct mock *m=v; assert(len==1 && *n=='b' && pid==20); m->stops++; return 202;
}
int main(void) {
    struct mock m={.state={2,2},.alive={1,1},.health=2};
    struct dinit_controller c[2]={
        {.service={.desired={PATH,sizeof(PATH)-1,0,0},.phase=DINIT_RUNNING,.pid=10,.max_failures=3},.name="a",.name_len=1},
        {.service={.desired={PATH,sizeof(PATH)-1,0,0},.phase=DINIT_RUNNING,.pid=20,.max_failures=3},.name="b",.name_len=1}};
    struct dinit_monitor mon={.controller=&c[1],.timeout_ms=100};
    struct dinit_fleet_entry entries[]={{&c[0],0},{&c[1],&mon}};
    struct dinit_fleet f={.entries=entries,.count=2};
    struct dinit_kernel k={&m,snapshot,status,reap,start,poll,zombie};
    struct dinit_monitor_io io={&m,observe,stop}; size_t idx=99;
    assert(dinit_fleet_step(&f,&k,&io,0,&idx)==DINIT_FLEET_IDLE && idx==0);
    assert(dinit_fleet_step(&f,&k,&io,0,&idx)==DINIT_FLEET_IDLE && idx==1);
    m.state[0]=3;
    assert(dinit_fleet_step(&f,&k,&io,10,&idx)==DINIT_FLEET_PROGRESS && idx==0 && m.reaps==1);
    assert(c[0].service.phase==DINIT_BACKOFF && c[0].service.retry_at==1010);
    m.health=3;
    assert(dinit_fleet_step(&f,&k,&io,11,&idx)==DINIT_FLEET_PROGRESS && idx==1 && m.stops==1);
    assert(dinit_fleet_step(&f,&k,&io,1009,&idx)==DINIT_FLEET_IDLE && idx==0 && !m.starts);
    m.poll_error=-2;
    assert(dinit_fleet_step(&f,&k,&io,1010,&idx)==DINIT_FLEET_UNCERTAIN && idx==1);
    assert(dinit_fleet_step(&f,&k,&io,1011,&idx)==DINIT_FLEET_PROGRESS && idx==0 && m.starts==1);
    assert(dinit_fleet_step(&f,&k,&io,1012,&idx)==DINIT_FLEET_UNCERTAIN && idx==1 && m.stops==1);
    m.poll_error=0;
    assert(dinit_fleet_step(&f,&k,&io,1013,&idx)==DINIT_FLEET_PROGRESS && idx==0 && c[0].service.pid==10);
    /* Bad topologies are rejected before any cursor or service mutation. */
    size_t before=f.next; idx=99; unsigned reads=m.reads[0]+m.reads[1];
    entries[1].controller=&c[0];
    assert(dinit_fleet_step(&f,&k,&io,0,&idx)==DINIT_FLEET_ERROR && f.next==before && idx==99);
    entries[1].controller=&c[1]; c[1].name="a";
    assert(dinit_fleet_step(&f,&k,&io,0,&idx)==DINIT_FLEET_ERROR && f.next==before && idx==99);
    c[1].name="b"; mon.controller=&c[0];
    assert(dinit_fleet_step(&f,&k,&io,0,&idx)==DINIT_FLEET_ERROR && f.next==before && idx==99);
    mon.controller=&c[1];
    assert(dinit_fleet_step(&f,&k,0,0,&idx)==DINIT_FLEET_ERROR && f.next==before && idx==99);
    assert(reads==m.reads[0]+m.reads[1]);
    /* b depends on a: only fresh Running observations release a new start.
     * Existing/in-flight services are never forgotten when a is unhealthy. */
    struct dinit_boot_graph g; dinit_graph_init(&g); size_t a,b;
    assert(!dinit_graph_add(&g,"a",1,&a) && !dinit_graph_add(&g,"b",1,&b));
    assert(!dinit_graph_depend(&g,b,a) && !dinit_graph_finalize(&g));
    f.dependencies=&g; entries[1].monitor=0; c[1].service.phase=DINIT_IDLE; c[1].service.pid=0;
    c[0].service.phase=DINIT_BACKOFF; f.next=1; unsigned starts=m.starts;
    assert(dinit_fleet_step(&f,&k,&io,2000,&idx)==DINIT_FLEET_WAIT_DEPENDENCY && idx==1 && m.starts==starts);
    c[0].service.phase=DINIT_RUNNING; c[0].service.pid=10; m.state[0]=1; f.next=1;
    assert(dinit_fleet_step(&f,&k,&io,2001,&idx)==DINIT_FLEET_WAIT_DEPENDENCY && m.starts==starts);
    m.state[0]=2; m.status_error=-11; f.next=1;
    assert(dinit_fleet_step(&f,&k,&io,2002,&idx)==DINIT_FLEET_WAIT_DEPENDENCY && m.starts==starts);
    m.status_error=-5; f.next=1;
    assert(dinit_fleet_step(&f,&k,&io,2003,&idx)==DINIT_FLEET_ERROR && idx==1 && m.starts==starts);
    m.status_error=0; m.alive[1]=0; f.next=1;
    assert(dinit_fleet_step(&f,&k,&io,2004,&idx)==DINIT_FLEET_PROGRESS && m.starts==starts+1);
    assert(c[1].service.phase==DINIT_START_PENDING && c[1].service.token==102);
    c[0].service.phase=DINIT_BACKOFF; m.poll_error=-11; f.next=1;
    assert(dinit_fleet_step(&f,&k,&io,2005,&idx)==DINIT_FLEET_IDLE && c[1].service.token==102);
    puts("dinit fleet dispatcher: OK");
}
