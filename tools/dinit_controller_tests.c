#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../system/dinit/controller.h"
#define PATH "/system/services/demo.elf"
struct mock { int exists, snapshot_error, status_error, reap_error, submit_error, poll_error, zombie_error, zombie_found; int32_t result, exit_code; uint32_t pid, state, has_exit; uint64_t caps, expected_grant; unsigned starts, reaps; };
static int snapshot(void *v, const char *n, size_t nl, struct dinit_snapshot *s, char *path, size_t cap) {
    struct mock *m = v; (void)n; (void)nl; if (m->snapshot_error) return m->snapshot_error;
    if (!m->exists) return -2;
    assert(cap >= sizeof(PATH)); memcpy(path, PATH, sizeof(PATH));
    *s = (struct dinit_snapshot){ {path, sizeof(PATH)-1, 0, m->caps}, m->pid, m->state }; return 0;
}
static int status(void *v, uint32_t pid, uint32_t *state, int32_t *exitcode, uint32_t *has) {
    struct mock *m = v; assert(pid == m->pid); if (m->status_error) return m->status_error;
    *state = m->state; *exitcode = m->exit_code; *has = m->has_exit; return 0;
}
static int reap(void *v, const char *n, size_t nl, uint32_t pid, int32_t *code) {
    struct mock *m = v; (void)n; (void)nl; assert(pid == m->pid); if (m->reap_error) return m->reap_error;
    m->reaps++; m->exists = 0; *code = m->exit_code; return 0;
}
static long start(void *v, const char *n, size_t nl, const char *p, size_t pl, uint64_t caps) {
    struct mock *m = v; assert(caps == m->expected_grant); assert(nl == 4 && !memcmp(n,"demo",4)); assert(pl == sizeof(PATH)-1 && !memcmp(p,PATH,pl));
    m->starts++; return m->submit_error ? m->submit_error : 7;
}
static int poll(void *v, uint64_t token, int32_t *r, uint32_t *pid) {
    struct mock *m = v; assert(token == 7); if (m->poll_error) return m->poll_error;
    *r = m->result; *pid = m->pid; return 0;
}
static int zombie(void *v, const char *n, size_t len, uint32_t *pid, int32_t *code) {
    struct mock *m=v; assert(len==4 && !memcmp(n,"demo",4));
    if (m->zombie_error) return m->zombie_error;
    if (!m->zombie_found) return -2;
    *pid=41; *code=1; return 0;
}
int main(void) {
    struct mock m = {.pid = 41, .state = 2};
    struct dinit_controller c = { .service = {.desired = {PATH,sizeof(PATH)-1,0,0}, .max_failures = 3}, .name="demo", .name_len=4 };
    struct dinit_kernel k = {&m,snapshot,status,reap,start,poll,zombie};
    m.snapshot_error=-5; assert(dinit_controller_step(&c,&k,0)==DINIT_STEP_ERROR); assert(!m.starts);
    m.snapshot_error=0; m.zombie_error=-11; assert(dinit_controller_step(&c,&k,0)==DINIT_STEP_ERROR && !m.starts);
    m.zombie_error=0; m.zombie_found=1; assert(dinit_controller_step(&c,&k,0)==DINIT_STEP_CONFLICT && !m.starts);
    m.zombie_found=0; assert(dinit_controller_step(&c,&k,0)==DINIT_STEP_PROGRESS); assert(m.starts==1);
    m.poll_error=-11; assert(dinit_controller_step(&c,&k,1)==DINIT_STEP_IDLE); assert(m.starts==1);
    m.poll_error=0; m.result=-17; m.exists=1; m.caps=1;
    assert(dinit_controller_step(&c,&k,2)==DINIT_STEP_PROGRESS);
    assert(dinit_controller_step(&c,&k,3)==DINIT_STEP_CONFLICT); assert(m.starts==1);
    m.caps=0; assert(dinit_controller_step(&c,&k,4)==DINIT_STEP_PROGRESS); assert(c.service.pid==41);
    m.status_error=-2; assert(dinit_controller_step(&c,&k,5)==DINIT_STEP_IDLE); assert(m.starts==1);
    m.status_error=0; m.state=3; m.has_exit=1; m.exit_code=1; m.reap_error=-11;
    assert(dinit_controller_step(&c,&k,6)==DINIT_STEP_IDLE); assert(m.reaps==0);
    m.reap_error=0; assert(dinit_controller_step(&c,&k,7)==DINIT_STEP_PROGRESS); assert(m.reaps==1);
    assert(dinit_controller_step(&c,&k,1006)==DINIT_STEP_IDLE);
    assert(dinit_controller_step(&c,&k,1007)==DINIT_STEP_PROGRESS); assert(m.starts==2);
    /* A missing result may still have a worker in flight. Neither a missing
     * process nor a later live one authorizes a second start or adoption. */
    m.poll_error=-2; m.exists=0;
    assert(dinit_controller_step(&c,&k,1008)==DINIT_STEP_CONFLICT);
    assert(c.service.phase==DINIT_START_PENDING && c.service.token==7 && m.starts==2);
    assert(dinit_controller_step(&c,&k,1009)==DINIT_STEP_CONFLICT && m.starts==2);
    m.exists=1; m.state=2;
    assert(dinit_controller_step(&c,&k,1010)==DINIT_STEP_CONFLICT && m.starts==2);
    /* If the original completion becomes available it can still be consumed. */
    m.poll_error=0; m.result=0;
    assert(dinit_controller_step(&c,&k,1011)==DINIT_STEP_PROGRESS && c.service.pid==41);
    /* The worker hardcodes UID 0 but accepts an explicitly scoped grant. */
    struct mock grant = {.pid=50, .state=2, .expected_grant=4};
    struct dinit_kernel kg = {&grant,snapshot,status,reap,start,poll,zombie};
    struct dinit_controller cg = {.service={.desired={PATH,sizeof(PATH)-1,7,4},.max_failures=3},.name="demo",.name_len=4};
    assert(dinit_controller_step(&cg,&kg,0)==DINIT_STEP_ERROR && grant.starts==0);
    cg.service.desired.uid=0;
    assert(dinit_controller_step(&cg,&kg,0)==DINIT_STEP_PROGRESS && grant.starts==1);
    puts("dinit controller: OK");
}
