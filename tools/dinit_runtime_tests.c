#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../system/dinit/runtime.h"
#define PATH "/system/services/test.elf"
static const unsigned char manifest[]=
    "[service]\nname=a\nspawn=elf:" PATH "\nrestart=always\n"
    "[service]\nname=b\nspawn=elf:" PATH "\ndeps=a\nrestart=on-fail\ndeadline_ms=100\n"
    "[service]\nname=c\nspawn=elf:" PATH "\ndeps=b\nrestart=always\n";
static const unsigned char good_config[]="on boot\nmount erofs /dev/system /system ro\nmount ext2 /dev/data /userdata rw\n";
struct mock { const unsigned char *config; size_t len; int state[3],alive[3],fail_start[3],poll_error;
    uint64_t caps[3]; unsigned starts[3],stops,reaps; char stop_order[4]; };
static struct dinit_runtime r, scratch, saved;
static const struct dinit_runtime_options options[3]={
    {.name="a",.name_len=1,.image_path=PATH,.image_path_len=sizeof(PATH)-1,.max_failures=3},
    {.name="b",.name_len=1,.image_path=PATH,.image_path_len=sizeof(PATH)-1,.caps=UINT64_C(1)<<10,.max_failures=3,.monitor_heartbeat=1},
    {.name="c",.name_len=1,.image_path=PATH,.image_path_len=sizeof(PATH)-1,.max_failures=3}};
static unsigned by_name(const char *n,size_t len) { assert(len==1 && *n>='a' && *n<='c'); return (unsigned)(*n-'a'); }
static unsigned by_pid(uint32_t pid) { assert(pid>=10 && pid<=12); return pid-10; }
static int64_t generation(void *v) { (void)v; return 5; }
static int64_t unavailable(void *v) { (void)v; return -2; }
struct changing_source {
    const unsigned char *bytes; size_t len;
    uint64_t generation; unsigned calls, change_checks; int fail_check;
};
static int64_t changing_generation(void *v) {
    struct changing_source *s=v;
    ++s->calls;
    /* Reading the manifest uses one generation call; the runtime's second
     * call is its post-planning validation. */
    if (!(s->calls%2)) {
        if (s->fail_check) return s->fail_check;
        if (s->change_checks) { ++s->generation; --s->change_checks; }
    }
    return (int64_t)s->generation;
}
static int64_t changing_read(void *v,void *out,size_t off,size_t len,uint64_t generation_id) {
    struct changing_source *s=v;
    if (generation_id!=s->generation) return -116;
    if (off>=s->len) return 0;
    if (len>s->len-off) len=s->len-off;
    memcpy(out,s->bytes+off,len); return (int64_t)len;
}
static int64_t read_config(void *v,void *out,size_t off,size_t len,uint64_t gen) {
    struct mock *m=v; assert(gen==5); if(off>=m->len) return 0;
    if(len>m->len-off) len=m->len-off;
    memcpy(out,m->config+off,len); return (int64_t)len;
}
static int snapshot(void *v,const char *n,size_t len,struct dinit_snapshot *s,char *p,size_t cap) {
    struct mock *m=v; unsigned i=by_name(n,len); if (!m->alive[i] || m->state[i]==3) return -2;
    assert(cap>=sizeof(PATH)); memcpy(p,PATH,sizeof(PATH));
    *s=(struct dinit_snapshot){{p,sizeof(PATH)-1,0,m->caps[i]},10+i,(uint32_t)m->state[i]}; return 0;
}
static int status(void *v,uint32_t pid,uint32_t *state,int32_t *code,uint32_t *has) {
    struct mock *m=v; unsigned i=by_pid(pid); if(!m->alive[i]) return -2;
    *state=(uint32_t)m->state[i]; *code=1; *has=m->state[i]==3; return 0;
}
static int reap(void *v,const char *n,size_t len,uint32_t pid,int32_t *code) {
    struct mock *m=v; unsigned i=by_name(n,len); assert(pid==10+i && m->state[i]==3);
    m->alive[i]=0; m->reaps++; *code=1; return 0;
}
static long start(void *v,const char *n,size_t len,const char *path,size_t plen,uint64_t caps) {
    struct mock *m=v; unsigned i=by_name(n,len); assert(plen==sizeof(PATH)-1 && !memcmp(path,PATH,plen));
    assert(!m->alive[i]); m->starts[i]++;
    if (!m->fail_start[i]) { m->alive[i]=1; m->state[i]=2; m->caps[i]=caps; }
    return 100+i;
}
static int poll(void *v,uint64_t token,int32_t *result,uint32_t *pid) {
    struct mock *m=v; if(m->poll_error) return m->poll_error;
    assert((token>=100 && token<103) || (token>=200 && token<203));
    unsigned i=(unsigned)(token%100);
    *result=(token<200 && m->fail_start[i]) ? -5 : 0;
    *pid=*result ? 0 : 10+i; return 0;
}
static int zombie(void *v,const char *n,size_t len,uint32_t *pid,int32_t *code) {
    struct mock *m=v; unsigned i=by_name(n,len); if(!m->alive[i] || m->state[i]!=3) return -2;
    *pid=10+i; *code=1; return 0;
}
static int observe(void *v,uint32_t pid,uint64_t timeout,uint32_t *health) {
    (void)v; assert(pid==11 && timeout==100); *health=2; return 0;
}
static long stop(void *v,const char *n,size_t len,uint32_t pid) {
    struct mock *m=v; unsigned i=by_name(n,len); assert(pid==10+i && m->alive[i]);
    m->stop_order[m->stops++]=*n; m->alive[i]=0; return 200+i;
}
static void setup(struct mock *m,struct dinit_kernel *k,struct dinit_monitor_io *mio,struct dinit_config_io *cio) {
    memset(&r,0,sizeof(r)); *m=(struct mock){.config=good_config,.len=sizeof(good_config)-1};
    *k=(struct dinit_kernel){m,snapshot,status,reap,start,poll,zombie};
    *mio=(struct dinit_monitor_io){m,observe,stop}; *cio=(struct dinit_config_io){m,generation,read_config};
}
static uint64_t boot(struct mock *m,struct dinit_kernel *k,struct dinit_monitor_io *mio) {
    (void)m; size_t idx; uint64_t now=0;
    for (;now<200;now++) {
        enum dinit_runtime_result result=dinit_runtime_step(&r,k,mio,now,&idx);
        assert(result!=DINIT_RUNTIME_ERROR && result!=DINIT_RUNTIME_BOOT_FAILED);
        if(result==DINIT_RUNTIME_BOOTED) return now;
    }
    assert(0); return 0;
}
int main(void) {
    struct mock m; struct dinit_kernel k; struct dinit_monitor_io mio; struct dinit_config_io cio; size_t idx;
    setup(&m,&k,&mio,&cio);
    struct dinit_runtime_status view;
    struct dinit_runtime_service_status service_view, unchanged;
    assert(!dinit_runtime_get_status(&r,&view) && view.phase==DINIT_RUNTIME_EMPTY && !view.count);
    memset(&service_view,0xa5,sizeof(service_view)); memcpy(&unchanged,&service_view,sizeof(unchanged));
    assert(dinit_runtime_get_service_status(&r,0,&service_view)==-2 && !memcmp(&service_view,&unchanged,sizeof(unchanged)));
    assert(dinit_runtime_get_status(&r,(struct dinit_runtime_status *)(void *)&r)==-22);
    assert(dinit_runtime_get_service_status(&r,0,(struct dinit_runtime_service_status *)(void *)&r)==-22);
    assert(dinit_runtime_get_status(0,&view)==-22 && dinit_runtime_get_service_status(&r,0,0)==-22);
    struct mock mm={.config=manifest,.len=sizeof(manifest)-1};
    struct dinit_config_io manifest_io={&mm,generation,read_config};
    assert(!dinit_runtime_prepare_snapshots(&r,&cio,&manifest_io,options,3));
    assert(r.phase==DINIT_RUNTIME_BOOT && r.config_generation==5 && r.manifest_generation==5 && r.manifest.count==3);
    assert(dinit_runtime_prepare(&r,&cio,manifest,sizeof(manifest)-1,options,3)==-16);
    assert(dinit_runtime_shutdown(&r)==-16);
    assert(!dinit_runtime_get_status(&r,&view) && view.count==3 && view.config_generation==5 &&
        view.manifest_generation==5 && !view.have_time);
    assert(!dinit_runtime_get_service_status(&r,1,&service_view) && service_view.name_len==1 &&
        service_view.name[0]=='b' && service_view.dependencies==1 && service_view.phase==DINIT_IDLE &&
        service_view.boot_state==DINIT_GRAPH_PENDING && service_view.flags==DINIT_STATUS_MONITOR_ENABLED &&
        service_view.heartbeat_timeout_ms==100);
    assert(dinit_runtime_step(&r,&k,&mio,0,&idx)==DINIT_RUNTIME_PROGRESS);
    assert(dinit_runtime_step(&r,&k,&mio,0,&idx)==DINIT_RUNTIME_PROGRESS);
    assert(!dinit_runtime_get_service_status(&r,0,&service_view) &&
        service_view.phase==DINIT_START_PENDING && (service_view.flags&DINIT_STATUS_START_PENDING));
    uint64_t now=boot(&m,&k,&mio); assert(r.phase==DINIT_RUNTIME_ACTIVE);
    assert(m.starts[0]==1 && m.starts[1]==1 && m.starts[2]==1);
    memcpy(&saved,&r,sizeof(r));
    assert(!dinit_runtime_get_status(&r,&view) && view.phase==DINIT_RUNTIME_ACTIVE && view.have_time && view.last_now==now);
    assert(!dinit_runtime_get_service_status(&r,1,&service_view) && service_view.pid==11 &&
        service_view.phase==DINIT_RUNNING && service_view.boot_state==DINIT_GRAPH_OK &&
        service_view.policy==DINIT_ON_FAILURE && service_view.max_failures==3);
    assert(!memcmp(&saved,&r,sizeof(r)) && m.starts[0]==1 && !m.stops);
    r.monitors[1].stop_token=123; r.monitors[1].uncertain=1;
    assert(!dinit_runtime_get_service_status(&r,1,&service_view) &&
        (service_view.flags & (DINIT_STATUS_MONITOR_ENABLED|DINIT_STATUS_MONITOR_STOP_PENDING|DINIT_STATUS_MONITOR_UNCERTAIN))==
        (DINIT_STATUS_MONITOR_ENABLED|DINIT_STATUS_MONITOR_STOP_PENDING|DINIT_STATUS_MONITOR_UNCERTAIN));
    r.monitors[1].stop_token=0; r.monitors[1].uncertain=0;
    memcpy(&unchanged,&service_view,sizeof(unchanged));
    assert(dinit_runtime_get_service_status(&r,3,&service_view)==-2 && !memcmp(&service_view,&unchanged,sizeof(unchanged)));
    r.entries[1].controller=0;
    assert(dinit_runtime_get_service_status(&r,1,&service_view)==-22 && !memcmp(&service_view,&unchanged,sizeof(unchanged)));
    r.entries[1].controller=&r.controllers[1];
    r.controllers[1].name=r.controllers[1].name+2; /* no longer the graph's borrowed name */
    assert(dinit_runtime_get_service_status(&r,1,&service_view)==-22 && !memcmp(&service_view,&unchanged,sizeof(unchanged)));
    r.controllers[1].name=r.graph.nodes[1].name;
    assert(dinit_runtime_step(&r,&k,&mio,now-1,&idx)==DINIT_RUNTIME_ERROR);
    /* Crash c, observe its exit, back off, then restart without duplicating a/b. */
    m.state[2]=3;
    for (unsigned i=0;i<6 && !m.reaps;i++) assert(dinit_runtime_step(&r,&k,&mio,++now,&idx)!=DINIT_RUNTIME_ERROR);
    assert(m.reaps==1 && r.controllers[2].service.phase==DINIT_BACKOFF);
    now+=1001;
    for (unsigned i=0;i<10 && m.starts[2]<2;i++) assert(dinit_runtime_step(&r,&k,&mio,++now,&idx)!=DINIT_RUNTIME_ERROR);
    for (unsigned i=0;i<10 && r.controllers[2].service.phase!=DINIT_RUNNING;i++) assert(dinit_runtime_step(&r,&k,&mio,++now,&idx)!=DINIT_RUNTIME_ERROR);
    assert(m.starts[0]==1 && m.starts[1]==1 && m.starts[2]==2 && r.controllers[2].service.phase==DINIT_RUNNING);
    assert(!dinit_runtime_shutdown(&r));
    enum dinit_runtime_result event=DINIT_RUNTIME_IDLE;
    for (unsigned i=0;i<20 && event!=DINIT_RUNTIME_SHUTDOWN_COMPLETE;i++) {
        event=dinit_runtime_step(&r,&k,&mio,++now,&idx);
        assert(event!=DINIT_RUNTIME_ERROR && event!=DINIT_RUNTIME_SERVICE_UNCERTAIN);
    }
    assert(event==DINIT_RUNTIME_SHUTDOWN_COMPLETE && r.phase==DINIT_RUNTIME_STOPPED);
    assert(!dinit_runtime_get_status(&r,&view) && view.phase==DINIT_RUNTIME_STOPPED && view.count==3);
    assert(!dinit_runtime_get_service_status(&r,2,&service_view) && service_view.phase==DINIT_EXITED && !service_view.pid);
    assert(m.stops==3 && !memcmp(m.stop_order,"cba",3));
    assert(dinit_runtime_step(&r,&k,&mio,++now,&idx)==DINIT_RUNTIME_ERROR);
    /* c depends on b, which depends on a. A still-recorded Running b must not
     * let c restart while the transitive ancestor a is merely Created. */
    setup(&m,&k,&mio,&cio); assert(!dinit_runtime_prepare(&r,&cio,manifest,sizeof(manifest)-1,options,3));
    now=boot(&m,&k,&mio); m.state[2]=3; r.fleet.next=2;
    assert(dinit_runtime_step(&r,&k,&mio,++now,&idx)==DINIT_RUNTIME_PROGRESS && idx==2 && m.reaps==1);
    assert(r.controllers[2].service.phase==DINIT_BACKOFF && m.starts[2]==1);
    m.state[0]=1; now+=1001; r.fleet.next=2;
    assert(dinit_runtime_step(&r,&k,&mio,now,&idx)==DINIT_RUNTIME_WAIT_DEPENDENCY && idx==2 && m.starts[2]==1);
    m.state[0]=2; r.fleet.next=2;
    assert(dinit_runtime_step(&r,&k,&mio,++now,&idx)==DINIT_RUNTIME_PROGRESS && idx==2 && m.starts[2]==2);
    /* Live updates are staged: only policy/deadline/limit change, with no
     * restart or loss of PID, history, graph state or borrowed pointers. */
    setup(&m,&k,&mio,&cio); memset(&scratch,0,sizeof(scratch));
    assert(!dinit_runtime_prepare_snapshots(&r,&cio,&manifest_io,options,3));
    now=boot(&m,&k,&mio);
    unsigned char revised[sizeof(manifest)]; memcpy(revised,manifest,sizeof(manifest));
    char *restart=strstr((char *)revised,"restart=always"); assert(restart); memcpy(restart+8,"onfail",6);
    char *deadline=strstr((char *)revised,"deadline_ms=100"); assert(deadline); memcpy(deadline+12,"250",3);
    struct changing_source updated={.bytes=revised,.len=sizeof(revised)-1,.generation=6};
    struct dinit_config_io revised_io={&updated,changing_generation,changing_read};
    struct dinit_runtime_options reload_options[3]; memcpy(reload_options,options,sizeof(reload_options)); reload_options[0].max_failures=9;
    const char *old_name=r.controllers[0].name, *old_path=r.controllers[0].service.desired.path;
    r.controllers[0].service.failures=2;
    assert(!dinit_runtime_reload(&r,&scratch,&cio,&revised_io,reload_options,3));
    assert(r.phase==DINIT_RUNTIME_ACTIVE && r.controllers[0].service.policy==DINIT_ON_FAILURE &&
        r.controllers[0].service.max_failures==9 && r.controllers[0].service.failures==2 &&
        r.controllers[0].service.pid==10 && r.controllers[0].name==old_name &&
        r.controllers[0].service.desired.path==old_path && r.monitors[1].timeout_ms==250 &&
        r.graph.nodes[0].state==DINIT_GRAPH_OK && r.manifest_generation==6 && m.starts[0]==1 && !m.stops);
    assert(!dinit_runtime_get_status(&r,&view) && view.manifest_generation==6);
    assert(!dinit_runtime_get_service_status(&r,0,&service_view) && service_view.pid==10 &&
        service_view.policy==DINIT_ON_FAILURE && service_view.failures==2 && service_view.max_failures==9);
    assert(!dinit_runtime_get_service_status(&r,1,&service_view) && service_view.heartbeat_timeout_ms==250);
    assert(dinit_runtime_step(&r,&k,&mio,++now,&idx)!=DINIT_RUNTIME_ERROR);
    /* In-flight heartbeat stops reject reload before touching the source;
     * failed preparation and incompatible graph or authority preserve every
     * byte of the live object and issue no kernel calls. */
    memset(&scratch,0,sizeof(scratch)); r.monitors[1].stop_token=99; memcpy(&saved,&r,sizeof(r));
    assert(dinit_runtime_reload(&r,&scratch,&cio,&revised_io,reload_options,3)==-16);
    assert(!memcmp(&saved,&r,sizeof(r)) && scratch.phase==DINIT_RUNTIME_EMPTY);
    r.monitors[1].stop_token=0; memcpy(&saved,&r,sizeof(r));
    struct dinit_config_io missing={&updated,unavailable,changing_read};
    assert(dinit_runtime_reload(&r,&scratch,&cio,&missing,reload_options,3)==-2);
    assert(!memcmp(&saved,&r,sizeof(r)) && scratch.phase==DINIT_RUNTIME_FAULT);
    memset(&scratch,0,sizeof(scratch)); updated.generation=5;
    assert(dinit_runtime_reload(&r,&scratch,&cio,&revised_io,reload_options,3)==-116);
    assert(!memcmp(&saved,&r,sizeof(r))); updated.generation=7;
    unsigned char altered_init[sizeof(good_config)]; memcpy(altered_init,good_config,sizeof(good_config));
    altered_init[2]='\t'; struct mock init_changed={.config=altered_init,.len=sizeof(altered_init)-1};
    struct dinit_config_io init_changed_io={&init_changed,generation,read_config};
    memset(&scratch,0,sizeof(scratch));
    assert(dinit_runtime_reload(&r,&scratch,&init_changed_io,&revised_io,reload_options,3)==-95);
    assert(!memcmp(&saved,&r,sizeof(r)));
    memset(&scratch,0,sizeof(scratch)); reload_options[0].caps=UINT64_C(1)<<7;
    assert(dinit_runtime_reload(&r,&scratch,&cio,&revised_io,reload_options,3)==-95);
    assert(!memcmp(&saved,&r,sizeof(r)));
    memset(&scratch,0,sizeof(scratch)); reload_options[0].caps=0;
    char *dep=strstr((char *)revised,"deps=b"); assert(dep); dep[5]='a';
    updated.generation=6;
    assert(dinit_runtime_reload(&r,&scratch,&cio,&revised_io,reload_options,3)==-116);
    assert(!memcmp(&saved,&r,sizeof(r))); updated.generation=7;
    memset(&scratch,0,sizeof(scratch));
    assert(dinit_runtime_reload(&r,&scratch,&cio,&revised_io,reload_options,3)==-95);
    assert(!memcmp(&saved,&r,sizeof(r)) && m.starts[0]==1 && m.starts[1]==1 && m.starts[2]==1 && !m.stops);
    assert(dinit_runtime_reload(&r,&r,&cio,&revised_io,reload_options,3)==-22);
    /* A lost stop result freezes shutdown: no dependent or prerequisite gets
     * another stop until external recovery resolves the in-flight request. */
    setup(&m,&k,&mio,&cio); assert(!dinit_runtime_prepare(&r,&cio,manifest,sizeof(manifest)-1,options,3));
    now=boot(&m,&k,&mio); assert(!dinit_runtime_shutdown(&r));
    assert(dinit_runtime_step(&r,&k,&mio,++now,&idx)==DINIT_RUNTIME_PROGRESS && idx==2 && m.stops==1);
    assert(!dinit_runtime_get_service_status(&r,2,&service_view) &&
        (service_view.flags & (DINIT_STATUS_SHUTDOWN_SELECTED|DINIT_STATUS_SHUTDOWN_STOP_PENDING))==
        (DINIT_STATUS_SHUTDOWN_SELECTED|DINIT_STATUS_SHUTDOWN_STOP_PENDING));
    m.poll_error=-2;
    assert(dinit_runtime_step(&r,&k,&mio,++now,&idx)==DINIT_RUNTIME_SERVICE_UNCERTAIN && idx==2);
    assert(!dinit_runtime_get_service_status(&r,2,&service_view) &&
        (service_view.flags&DINIT_STATUS_SHUTDOWN_UNCERTAIN));
    m.poll_error=0;
    assert(dinit_runtime_step(&r,&k,&mio,++now,&idx)==DINIT_RUNTIME_SERVICE_UNCERTAIN && m.stops==1);
    /* Failed critical startup propagates through the graph; degraded monitoring
     * does not turn the blocked services into phantom successes. */
    setup(&m,&k,&mio,&cio); struct dinit_runtime_options limited[3]; memcpy(limited,options,sizeof(limited));
    limited[0].max_failures=1; m.fail_start[0]=1;
    assert(!dinit_runtime_prepare(&r,&cio,manifest,sizeof(manifest)-1,limited,3));
    event=DINIT_RUNTIME_IDLE; now=0;
    for (unsigned i=0;i<50 && event!=DINIT_RUNTIME_BOOT_FAILED;i++) {
        event=dinit_runtime_step(&r,&k,&mio,now++,&idx); assert(event!=DINIT_RUNTIME_ERROR);
    }
    assert(event==DINIT_RUNTIME_BOOT_FAILED && r.phase==DINIT_RUNTIME_DEGRADED);
    assert(r.graph.nodes[0].state==DINIT_GRAPH_FAILED && r.graph.nodes[1].state==DINIT_GRAPH_BLOCKED &&
           r.graph.nodes[2].state==DINIT_GRAPH_BLOCKED && !m.starts[1] && !m.starts[2]);
    assert(dinit_runtime_shutdown(&r)==-16);
    assert(!dinit_runtime_get_status(&r,&view) && view.phase==DINIT_RUNTIME_DEGRADED && view.count==3);
    assert(!dinit_runtime_get_service_status(&r,1,&service_view) && service_view.boot_state==DINIT_GRAPH_BLOCKED);
    assert(dinit_runtime_step(&r,&k,&mio,now++,&idx)==DINIT_RUNTIME_SERVICE_EXHAUSTED && idx==0);
    assert(dinit_runtime_step(&r,&k,&mio,now++,&idx)==DINIT_RUNTIME_WAIT_DEPENDENCY && idx==1);
    /* Trusted grant ordering is independent of manifest ordering; capabilities
     * and heartbeat policy must stay attached to their exact service identity. */
    setup(&m,&k,&mio,&cio);
    struct dinit_runtime_options reordered[3]={options[2],options[0],options[1]};
    reordered[0].max_failures=7; reordered[1].max_failures=8; reordered[2].max_failures=9;
    assert(!dinit_runtime_prepare(&r,&cio,manifest,sizeof(manifest)-1,reordered,3));
    assert(r.controllers[0].service.max_failures==8 && r.controllers[1].service.max_failures==9 && r.controllers[2].service.max_failures==7);
    assert(r.controllers[0].service.desired.caps==0 && r.controllers[1].service.desired.caps==(UINT64_C(1)<<10));
    assert(!r.entries[0].monitor && r.entries[1].monitor==&r.monitors[1] && !r.entries[2].monitor);
    now=boot(&m,&k,&mio); assert(m.caps[0]==0 && m.caps[1]==(UINT64_C(1)<<10) && m.caps[2]==0);
    /* Changing manifest order must not move grants either; dependency waves
     * still start a before b before c despite c appearing first. */
    setup(&m,&k,&mio,&cio);
    static const unsigned char reverse_manifest[]=
        "[service]\nname=c\nspawn=elf:" PATH "\ndeps=b\nrestart=always\n"
        "[service]\nname=b\nspawn=elf:" PATH "\ndeps=a\nrestart=on-fail\ndeadline_ms=100\n"
        "[service]\nname=a\nspawn=elf:" PATH "\nrestart=always\n";
    assert(!dinit_runtime_prepare(&r,&cio,reverse_manifest,sizeof(reverse_manifest)-1,options,3));
    assert(r.controllers[0].name[0]=='c' && r.controllers[1].name[0]=='b' && r.controllers[2].name[0]=='a');
    assert(r.controllers[1].service.desired.caps==(UINT64_C(1)<<10) && r.entries[1].monitor==&r.monitors[1]);
    now=boot(&m,&k,&mio); assert(m.starts[0]==1 && m.starts[1]==1 && m.starts[2]==1 && m.caps[1]==(UINT64_C(1)<<10));
    /* Invalid config, path, grants and capability/heartbeat combinations must
     * fail before any kernel service operation. */
    setup(&m,&k,&mio,&cio); static const unsigned char bad[]="on boot\nservice x /bad 3\n";
    m.config=bad; m.len=sizeof(bad)-1;
    assert(dinit_runtime_prepare(&r,&cio,manifest,sizeof(manifest)-1,options,3)==-95 && r.phase==DINIT_RUNTIME_FAULT);
    assert(!m.starts[0] && !m.stops);
    assert(!dinit_runtime_get_status(&r,&view) && view.phase==DINIT_RUNTIME_FAULT && !view.count &&
        !view.config_generation && !view.manifest_generation && !view.have_time);
    assert(dinit_runtime_get_service_status(&r,0,&service_view)==-2);
    setup(&m,&k,&mio,&cio); struct dinit_runtime_options badopts[3]; memcpy(badopts,options,sizeof(badopts));
    badopts[1].caps=0; assert(dinit_runtime_prepare(&r,&cio,manifest,sizeof(manifest)-1,badopts,3)==-22);
    setup(&m,&k,&mio,&cio); memcpy(badopts,options,sizeof(badopts)); badopts[1].caps|=UINT64_C(1)<<63;
    assert(dinit_runtime_prepare(&r,&cio,manifest,sizeof(manifest)-1,badopts,3)==-22);
    setup(&m,&k,&mio,&cio); memcpy(badopts,options,sizeof(badopts)); badopts[1].name="a";
    assert(dinit_runtime_prepare(&r,&cio,manifest,sizeof(manifest)-1,badopts,3)==-22 && !m.starts[0]);
    setup(&m,&k,&mio,&cio); memcpy(badopts,options,sizeof(badopts)); badopts[1].image_path="/system/services/other.elf";
    badopts[1].image_path_len=sizeof("/system/services/other.elf")-1;
    assert(dinit_runtime_prepare(&r,&cio,manifest,sizeof(manifest)-1,badopts,3)==-22 && !m.starts[0]);
    setup(&m,&k,&mio,&cio); assert(dinit_runtime_prepare(&r,&cio,manifest,sizeof(manifest)-1,options,2)==-22);
    setup(&m,&k,&mio,&cio); static const unsigned char builtin[]="[service]\nname=a\nspawn=proc:kernel_task\n";
    assert(dinit_runtime_prepare(&r,&cio,builtin,sizeof(builtin)-1,options,1)==-95 && !m.starts[0]);
    /* A changed manifest during init planning forces a complete retry. No
     * controller is stepped and no service can start before success. */
    setup(&m,&k,&mio,&cio);
    struct changing_source changed={.bytes=manifest,.len=sizeof(manifest)-1,.generation=5,.change_checks=1};
    struct dinit_config_io changing={&changed,changing_generation,changing_read};
    assert(!dinit_runtime_prepare_snapshots(&r,&cio,&changing,options,3));
    assert(changed.calls==4 && r.manifest_generation==6 && r.config_generation==5);
    assert(r.phase==DINIT_RUNTIME_BOOT && !m.starts[0] && !m.starts[1] && !m.starts[2]);
    setup(&m,&k,&mio,&cio); changed=(struct changing_source){.bytes=manifest,.len=sizeof(manifest)-1,.generation=5,.change_checks=3};
    assert(dinit_runtime_prepare_snapshots(&r,&cio,&changing,options,3)==-116);
    assert(changed.calls==6 && r.phase==DINIT_RUNTIME_FAULT && !m.starts[0]);
    setup(&m,&k,&mio,&cio); changed=(struct changing_source){.bytes=manifest,.len=sizeof(manifest)-1,.generation=5,.fail_check=-2};
    assert(dinit_runtime_prepare_snapshots(&r,&cio,&changing,options,3)==-2 && r.phase==DINIT_RUNTIME_FAULT && !m.starts[0]);
    /* The init snapshot can change independently; it gets the same bounded
     * validation and retry treatment as the manifest. */
    setup(&m,&k,&mio,&cio); changed=(struct changing_source){.bytes=good_config,.len=sizeof(good_config)-1,.generation=5,.change_checks=1};
    assert(!dinit_runtime_prepare_snapshots(&r,&changing,&manifest_io,options,3));
    assert(changed.calls==4 && r.config_generation==6 && r.manifest_generation==5 && !m.starts[0]);
    setup(&m,&k,&mio,&cio); changed=(struct changing_source){.bytes=good_config,.len=sizeof(good_config)-1,.generation=5,.change_checks=3};
    assert(dinit_runtime_prepare_snapshots(&r,&changing,&manifest_io,options,3)==-116 && r.phase==DINIT_RUNTIME_FAULT && !m.starts[0]);
    setup(&m,&k,&mio,&cio); manifest_io.generation=unavailable;
    assert(dinit_runtime_prepare_snapshots(&r,&cio,&manifest_io,options,3)==-2 && r.phase==DINIT_RUNTIME_FAULT && !m.starts[0]);
    setup(&m,&k,&mio,&cio); static const unsigned char bad_mount[]="on boot\nmount erofs /dev/system /system rw\n";
    m.config=bad_mount; m.len=sizeof(bad_mount)-1;
    assert(dinit_runtime_prepare(&r,&cio,manifest,sizeof(manifest)-1,options,3)==-22 && !m.starts[0]);
    puts("dinit integrated runtime: OK");
}
