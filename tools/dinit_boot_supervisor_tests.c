#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../system/dinit/boot_supervisor.h"
#define PATH "/system/services/demo.elf"
struct mock { int live[3], state[3], result[3], started[3], polls[3], exit_code[3], status_error[3], invalid_has[3]; };
static int id(const char *n, size_t len) {
    if (len == 1 && n[0] >= 'a' && n[0] <= 'c') return n[0] - 'a';
    assert(0); return -1;
}
static int snapshot(void *ctx, const char *n, size_t len, struct dinit_snapshot *s, char *p, size_t cap) {
    struct mock *m=ctx; int i=id(n,len); if (!m->live[i]) return -2;
    assert(cap >= sizeof(PATH)); memcpy(p,PATH,sizeof(PATH));
    *s=(struct dinit_snapshot){{p,sizeof(PATH)-1,0,0},(uint32_t)(10+i),(uint32_t)m->state[i]}; return 0;
}
static int status(void *ctx, uint32_t pid, uint32_t *state, int32_t *code, uint32_t *has) {
    struct mock *m=ctx; assert(pid >= 10 && pid <= 12); int i=(int)pid-10;
    if (m->status_error[i]) return m->status_error[i];
    if (!m->live[i]) return -2;
    *state=(uint32_t)m->state[i]; *code=m->exit_code[i]; *has=m->invalid_has[i] ? 2 : m->state[i]==3; return 0;
}
static int reap(void *ctx, const char *n, size_t len, uint32_t pid, int32_t *code) {
    struct mock *m=ctx; int i=id(n,len); assert(pid==(unsigned)(10+i)); m->live[i]=0; *code=m->exit_code[i]; return 0;
}
static long start(void *ctx, const char *n, size_t len, const char *p, size_t plen, uint64_t caps) {
    assert(caps == 0);
    struct mock *m=ctx; int i=id(n,len); assert(plen==sizeof(PATH)-1 && !memcmp(p,PATH,plen)); m->started[i]++; return 100+i;
}
static int poll(void *ctx, uint64_t token, int32_t *result, uint32_t *pid) {
    struct mock *m=ctx; int i=(int)token-100; assert(i>=0 && i<3); m->polls[i]++;
    if (m->polls[i]==1) return -11;
    *result=m->result[i]; *pid=m->result[i] ? 0 : (uint32_t)(10+i);
    if (!m->result[i]) { m->live[i]=1; m->state[i]=1; }
    return 0;
}
static int zombie(void *v, const char *n, size_t len, uint32_t *pid, int32_t *code) {
    (void)v; (void)n; (void)len; (void)pid; (void)code; return -2;
}
static void setup(struct dinit_boot_graph *g, struct dinit_controller *c) {
    dinit_graph_init(g); static const char *names[]={"a","b","c"};
    for (size_t i=0;i<3;i++) {
        size_t n; assert(!dinit_graph_add(g,names[i],1,&n) && n==i);
        c[i]=(struct dinit_controller){.service={.desired={PATH,sizeof(PATH)-1,0,0},.max_failures=1},.name=names[i],.name_len=1};
    }
    assert(!dinit_graph_depend(g,1,0)); assert(!dinit_graph_finalize(g));
}
static void exercise_success(void) {
    struct dinit_boot_graph g; struct dinit_controller c[3]; struct mock m={0}; setup(&g,c);
    struct dinit_boot_supervisor b={&g,c,3}; struct dinit_kernel k={&m,snapshot,status,reap,start,poll,zombie};
    for (int i=0;i<30;i++) assert(dinit_boot_step(&b,&k,(uint64_t)i)!=DINIT_BOOT_ERROR);
    assert(m.started[0]==1 && m.started[1]==0 && m.started[2]==1);
    assert(g.nodes[0].state==DINIT_GRAPH_RUNNING && g.nodes[2].state==DINIT_GRAPH_RUNNING);
    m.state[0]=2; m.state[2]=2;
    for (int i=30;i<60 && !m.live[1];i++) assert(dinit_boot_step(&b,&k,(uint64_t)i)!=DINIT_BOOT_ERROR);
    assert(m.live[1] && m.started[1]==1 && g.nodes[0].state==DINIT_GRAPH_OK);
    assert(dinit_boot_step(&b,&k,60)!=DINIT_BOOT_COMPLETE); /* Created is not Running. */
    m.state[1]=2;
    enum dinit_boot_result r=DINIT_BOOT_IDLE;
    for (int i=61;i<70 && r!=DINIT_BOOT_COMPLETE;i++) r=dinit_boot_step(&b,&k,(uint64_t)i);
    assert(r==DINIT_BOOT_COMPLETE);
}
static void exercise_failure(void) {
    struct dinit_boot_graph g; struct dinit_controller c[3]; struct mock m={0}; setup(&g,c); m.result[0]=-5;
    /* Adopt independent service c, but never start dependent b. */
    m.live[2]=1; m.state[2]=2;
    struct dinit_boot_supervisor b={&g,c,3}; struct dinit_kernel k={&m,snapshot,status,reap,start,poll,zombie};
    enum dinit_boot_result r=DINIT_BOOT_IDLE;
    for (int i=0;i<40 && r!=DINIT_BOOT_FAILED;i++) r=dinit_boot_step(&b,&k,(uint64_t)i);
    assert(r==DINIT_BOOT_FAILED && !m.started[1] && !m.started[2]);
    assert(g.nodes[0].state==DINIT_GRAPH_FAILED && g.nodes[1].state==DINIT_GRAPH_BLOCKED && g.nodes[2].state==DINIT_GRAPH_OK);
    c[0].name="wrong"; assert(dinit_boot_step(&b,&k,100)==DINIT_BOOT_ERROR);
}
static void exercise_early_exit(void) {
    struct dinit_boot_graph g; struct dinit_controller c[3]; struct mock m={0}; setup(&g,c);
    m.live[2]=1; m.state[2]=2;
    struct dinit_boot_supervisor b={&g,c,3}; struct dinit_kernel k={&m,snapshot,status,reap,start,poll,zombie};
    for (int i=0;i<20 && !m.live[0];i++) assert(dinit_boot_step(&b,&k,(uint64_t)i)!=DINIT_BOOT_ERROR);
    assert(m.live[0] && m.state[0]==1);
    m.state[0]=3; m.exit_code[0]=0;
    enum dinit_boot_result r=DINIT_BOOT_IDLE;
    for (int i=20;i<40 && r!=DINIT_BOOT_FAILED;i++) r=dinit_boot_step(&b,&k,(uint64_t)i);
    assert(r==DINIT_BOOT_FAILED && g.nodes[0].state==DINIT_GRAPH_FAILED && !m.started[1]);
}
static void exercise_dependency_lost_after_graph_success(void) {
    struct dinit_boot_graph g; struct dinit_controller c[3]; struct mock m={0}; setup(&g,c);
    struct dinit_boot_supervisor b={&g,c,3}; struct dinit_kernel k={&m,snapshot,status,reap,start,poll,zombie};
    assert(!dinit_graph_begin(&g,0) && !dinit_graph_finish(&g,0,1) && !dinit_graph_begin(&g,1));
    c[0].service.phase=DINIT_RUNNING; c[0].service.pid=10; m.live[0]=1; m.state[0]=3;
    /* b is graph-ready, but its parent died before the actual start. The
     * independent c can still be scheduled rather than being starved. */
    assert(dinit_boot_step(&b,&k,0)==DINIT_BOOT_PROGRESS && g.nodes[2].state==DINIT_GRAPH_RUNNING);
    assert(dinit_boot_step(&b,&k,1)==DINIT_BOOT_PROGRESS && m.started[2]==1 && !m.started[1]);
    m.state[0]=2;
    assert(dinit_boot_step(&b,&k,2)==DINIT_BOOT_PROGRESS && m.started[1]==1);
    assert(c[1].service.phase==DINIT_START_PENDING);
    /* A submitted start must still be polled if its dependency goes away. */
    m.state[0]=3;
    assert(dinit_boot_step(&b,&k,3)!=DINIT_BOOT_ERROR && m.polls[1]==1 && c[1].service.token==101);
    assert(dinit_boot_step(&b,&k,4)!=DINIT_BOOT_ERROR && m.polls[1]==2 && c[1].service.phase==DINIT_RUNNING);
    assert(m.started[1]==1);
}
static void exercise_uncertain_dependency(void) {
    struct dinit_boot_graph g; struct dinit_controller c[3]; struct mock m={0}; setup(&g,c);
    struct dinit_boot_supervisor b={&g,c,3}; struct dinit_kernel k={&m,snapshot,status,reap,start,poll,zombie};
    assert(!dinit_graph_begin(&g,0) && !dinit_graph_finish(&g,0,1) && !dinit_graph_begin(&g,1));
    c[0].service.phase=DINIT_RUNNING; c[0].service.pid=10; m.live[0]=1; m.state[0]=2;
    m.status_error[0]=-5;
    assert(dinit_boot_step(&b,&k,0)==DINIT_BOOT_ERROR && !m.started[1]);
    m.status_error[0]=0; m.invalid_has[0]=1;
    assert(dinit_boot_step(&b,&k,1)==DINIT_BOOT_ERROR && !m.started[1]);
    m.invalid_has[0]=0; m.status_error[0]=-11;
    assert(dinit_boot_step(&b,&k,2)==DINIT_BOOT_PROGRESS && !m.started[1]);
}
static void exercise_completion_rechecks_every_service(void) {
    struct dinit_boot_graph g; struct dinit_controller c[3]; struct mock m={0}; setup(&g,c);
    struct dinit_boot_supervisor b={&g,c,3}; struct dinit_kernel k={&m,snapshot,status,reap,start,poll,zombie};
    for (size_t i=0;i<3;++i) {
        assert(!dinit_graph_begin(&g,i) && !dinit_graph_finish(&g,i,1));
        c[i].service.phase=DINIT_RUNNING; c[i].service.pid=(uint32_t)(10+i);
        m.live[i]=1; m.state[i]=2;
    }
    m.state[0]=3;
    assert(dinit_boot_step(&b,&k,0)==DINIT_BOOT_IDLE);
    m.state[0]=2; m.state[1]=1;
    assert(dinit_boot_step(&b,&k,1)==DINIT_BOOT_IDLE);
    m.state[1]=2; m.status_error[2]=-11;
    assert(dinit_boot_step(&b,&k,2)==DINIT_BOOT_IDLE);
    m.status_error[2]=-5;
    assert(dinit_boot_step(&b,&k,3)==DINIT_BOOT_ERROR);
    m.status_error[2]=0;
    assert(dinit_boot_step(&b,&k,4)==DINIT_BOOT_COMPLETE);
    assert(!m.started[0] && !m.started[1] && !m.started[2]);
}
int main(void) { exercise_success(); exercise_failure(); exercise_early_exit();
    exercise_dependency_lost_after_graph_success(); exercise_uncertain_dependency();
    exercise_completion_rechecks_every_service(); puts("dinit boot supervisor: OK"); }
