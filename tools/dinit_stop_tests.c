#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../system/dinit/stop.h"
struct mock { int state,has_exit,code,status_error,reap_error,submit_error,poll_error,result; uint32_t reply_pid; unsigned stops,reaps,polls; };
static int status(void *v,uint32_t pid,uint32_t *state,int32_t *code,uint32_t *has) {
    struct mock *m=v; assert(pid==42); if(m->status_error) return m->status_error;
    *state=(uint32_t)m->state; *code=m->code; *has=(uint32_t)m->has_exit; return 0;
}
static int reap(void *v,const char *name,size_t len,uint32_t pid,int32_t *code) {
    struct mock *m=v; assert(len==4 && !memcmp(name,"demo",4) && pid==42);
    if(m->reap_error) return m->reap_error;
    m->reaps++; *code=m->code; return 0;
}
static long stop(void *v,const char *name,size_t len,uint32_t pid) {
    struct mock *m=v; assert(len==4 && !memcmp(name,"demo",4) && pid==42);
    m->stops++; return m->submit_error ? m->submit_error : 123;
}
static int poll(void *v,uint64_t token,int32_t *result,uint32_t *pid) {
    struct mock *m=v; assert(token==123); m->polls++; if(m->poll_error) return m->poll_error;
    *result=m->result; *pid=m->reply_pid; return 0;
}
static void init(struct mock *m,struct dinit_controller *c,struct dinit_stop *op) {
    *m=(struct mock){.state=2,.reply_pid=42};
    *c=(struct dinit_controller){.service={.phase=DINIT_RUNNING,.pid=42,.policy=DINIT_ALWAYS},.name="demo",.name_len=4};
    *op=(struct dinit_stop){.controller=c};
}
int main(void) {
    struct mock m; struct dinit_controller c; struct dinit_stop op; init(&m,&c,&op);
    struct dinit_kernel k={.ctx=&m,.status=status,.reap=reap,.poll=poll};
    struct dinit_monitor_io io={.ctx=&m,.stop=stop};
    m.submit_error=-11; assert(dinit_stop_step(&op,&k,&io)==DINIT_STOP_IDLE && !op.token);
    m.submit_error=0; assert(dinit_stop_step(&op,&k,&io)==DINIT_STOP_PROGRESS && op.token==123);
    m.poll_error=-11; assert(dinit_stop_step(&op,&k,&io)==DINIT_STOP_IDLE && m.stops==2);
    m.poll_error=0; assert(dinit_stop_step(&op,&k,&io)==DINIT_STOP_DONE && c.service.phase==DINIT_EXITED && !c.service.pid);
    assert(dinit_stop_step(&op,&k,&io)==DINIT_STOP_DONE && m.stops==2);
    init(&m,&c,&op); assert(dinit_stop_step(&op,&k,&io)==DINIT_STOP_PROGRESS); m.poll_error=-2;
    assert(dinit_stop_step(&op,&k,&io)==DINIT_STOP_UNCERTAIN);
    m.poll_error=0; assert(dinit_stop_step(&op,&k,&io)==DINIT_STOP_UNCERTAIN && m.stops==1);
    init(&m,&c,&op); assert(dinit_stop_step(&op,&k,&io)==DINIT_STOP_PROGRESS); m.reply_pid=43;
    assert(dinit_stop_step(&op,&k,&io)==DINIT_STOP_UNCERTAIN && c.service.pid==42);
    init(&m,&c,&op); assert(dinit_stop_step(&op,&k,&io)==DINIT_STOP_PROGRESS); m.result=-2;
    assert(dinit_stop_step(&op,&k,&io)==DINIT_STOP_PROGRESS);
    m.state=3; m.has_exit=1; m.code=17; m.reap_error=-11;
    assert(dinit_stop_step(&op,&k,&io)==DINIT_STOP_IDLE && !m.reaps);
    m.reap_error=0; assert(dinit_stop_step(&op,&k,&io)==DINIT_STOP_DONE && m.reaps==1 && m.stops==1);
    init(&m,&c,&op); assert(dinit_stop_step(&op,&k,&io)==DINIT_STOP_PROGRESS); m.result=-2;
    assert(dinit_stop_step(&op,&k,&io)==DINIT_STOP_PROGRESS);
    assert(dinit_stop_step(&op,&k,&io)==DINIT_STOP_UNCERTAIN && m.stops==1);
    init(&m,&c,&op); m.state=3; m.has_exit=1; m.code=9;
    assert(dinit_stop_step(&op,&k,&io)==DINIT_STOP_DONE && m.reaps==1 && !m.stops);
    init(&m,&c,&op); m.status_error=-2;
    assert(dinit_stop_step(&op,&k,&io)==DINIT_STOP_UNCERTAIN && !m.stops);
    init(&m,&c,&op); c.service.phase=DINIT_START_PENDING;
    assert(dinit_stop_step(&op,&k,&io)==DINIT_STOP_ERROR && !m.stops);
    init(&m,&c,&op); op.token=123;
    assert(dinit_stop_step(&op,&k,&io)==DINIT_STOP_UNCERTAIN && !m.polls);
    init(&m,&c,&op); assert(dinit_stop_step(&op,&k,&io)==DINIT_STOP_PROGRESS); c.service.pid=43;
    assert(dinit_stop_step(&op,&k,&io)==DINIT_STOP_UNCERTAIN && !m.polls);
    puts("dinit explicit stop: OK");
}
