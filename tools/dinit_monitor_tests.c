#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../system/dinit/monitor.h"
#define PATH "/system/services/a.elf"
struct mock { int state, status_err, observe_err, health, submit_err, poll_err, stop_result; unsigned stops, polls, starts, reaps; uint32_t reply_pid; };
static int snapshot(void *v, const char *n, size_t nl, struct dinit_snapshot *s, char *p, size_t cap) {
    (void)v;(void)n;(void)nl;(void)s;(void)p;(void)cap; return -2;
}
static int status(void *v, uint32_t pid, uint32_t *state, int32_t *code, uint32_t *has) {
    struct mock *m=v; assert(pid==50); if (m->status_err) return m->status_err;
    *state=(uint32_t)m->state; *code=1; *has=1; return 0;
}
static int reap(void *v, const char *n, size_t len, uint32_t pid, int32_t *code) {
    struct mock *m=v; assert(pid==50 && len==1 && *n=='a'); m->reaps++; *code=1; return 0;
}
static long start(void *v,const char *n,size_t len,const char *p,size_t pl,uint64_t caps) {
    struct mock *m=v; (void)n;(void)len;(void)p;(void)pl;(void)caps; m->starts++; return 111;
}
static int poll(void *v,uint64_t token,int32_t *result,uint32_t *pid) {
    struct mock *m=v; assert(token==123); m->polls++; if (m->poll_err) return m->poll_err;
    *result=m->stop_result; *pid=m->reply_pid; return 0;
}
static int observe(void *v,uint32_t pid,uint64_t timeout,uint32_t *health) {
    struct mock *m=v; assert(pid==50 && timeout==100); if (m->observe_err) return m->observe_err;
    *health=(uint32_t)m->health; return 0;
}
static long stop(void *v,const char *n,size_t len,uint32_t pid) {
    struct mock *m=v; assert(pid==50 && len==1 && !memcmp(n,"a",1)); m->stops++;
    return m->submit_err ? m->submit_err : 123;
}
static void init(struct mock *m, struct dinit_controller *c, struct dinit_monitor *w) {
    *m=(struct mock){.state=2,.health=2,.reply_pid=50};
    *c=(struct dinit_controller){.service={.desired={PATH,sizeof(PATH)-1,0,1024},.phase=DINIT_RUNNING,
        .policy=DINIT_ON_FAILURE,.pid=50,.max_failures=3},.name="a",.name_len=1};
    *w=(struct dinit_monitor){.controller=c,.timeout_ms=100};
}
static int zombie(void *v, const char *n, size_t len, uint32_t *pid, int32_t *code) {
    (void)v; (void)n; (void)len; (void)pid; (void)code; return -2;
}
int main(void) {
    struct mock m; struct dinit_controller c; struct dinit_monitor w; init(&m,&c,&w);
    struct dinit_kernel k={&m,snapshot,status,reap,start,poll,zombie}; struct dinit_monitor_io io={&m,observe,stop};
    assert(dinit_monitor_step(&w,&k,&io,0)==DINIT_MONITOR_IDLE && !m.stops);
    m.health=3; m.submit_err=-11;
    assert(dinit_monitor_step(&w,&k,&io,101)==DINIT_MONITOR_IDLE && !w.stop_token);
    m.submit_err=0; assert(dinit_monitor_step(&w,&k,&io,102)==DINIT_MONITOR_PROGRESS && w.stop_token==123);
    m.poll_err=-11; assert(dinit_monitor_step(&w,&k,&io,103)==DINIT_MONITOR_IDLE && m.stops==2);
    m.poll_err=0; assert(dinit_monitor_step(&w,&k,&io,104)==DINIT_MONITOR_PROGRESS);
    assert(c.service.phase==DINIT_BACKOFF && c.service.failures==1 && c.service.retry_at==1104 && !w.stop_token);
    assert(!m.starts);
    init(&m,&c,&w); m.health=3; assert(dinit_monitor_step(&w,&k,&io,200)==DINIT_MONITOR_PROGRESS);
    m.poll_err=-2; assert(dinit_monitor_step(&w,&k,&io,201)==DINIT_MONITOR_UNCERTAIN);
    m.poll_err=0; assert(dinit_monitor_step(&w,&k,&io,202)==DINIT_MONITOR_UNCERTAIN && m.stops==1 && !m.starts);
    init(&m,&c,&w); m.health=3; assert(dinit_monitor_step(&w,&k,&io,200)==DINIT_MONITOR_PROGRESS);
    m.stop_result=-2; m.state=3;
    assert(dinit_monitor_step(&w,&k,&io,201)==DINIT_MONITOR_PROGRESS);
    assert(dinit_monitor_step(&w,&k,&io,202)==DINIT_MONITOR_PROGRESS && m.reaps==1 && c.service.phase==DINIT_BACKOFF);
    init(&m,&c,&w); m.health=3; assert(dinit_monitor_step(&w,&k,&io,200)==DINIT_MONITOR_PROGRESS);
    m.reply_pid=51; assert(dinit_monitor_step(&w,&k,&io,201)==DINIT_MONITOR_UNCERTAIN);
    init(&m,&c,&w); m.health=4; assert(dinit_monitor_step(&w,&k,&io,1)==DINIT_MONITOR_ERROR && !m.stops);
    puts("dinit heartbeat monitor: OK");
}
