/* CI-only private ELF integration test for experimental Dinit policy. It is
 * not a replacement supervisor and never runs in a production image. */
#include "../system/dinit/boot_supervisor.h"
#include "../system/dinit/fleet.h"
#include "../system/dinit/stop.h"
#include "../system/dinit/private_abi.h"
#include "../system/dinit/init_config.h"
#include "../system/dinit/manifest_plan.h"
#include "../system/dinit/mount_policy.h"
#include "../system/dinit/runtime.h"

/* Freestanding structure assignments can emit these functions at -Os. */
void *memcpy(void *dst, const void *src, size_t n) {
    unsigned char *d = dst; const unsigned char *s = src;
    for (size_t i=0; i<n; ++i) d[i]=s[i];
    return dst;
}
void *memset(void *dst, int c, size_t n) {
    unsigned char *d = dst;
    for (size_t i=0; i<n; ++i) d[i]=(unsigned char)c;
    return dst;
}
static long call4(unsigned long nr, unsigned long a, unsigned long b, unsigned long c, unsigned long d) {
    register unsigned long r10 __asm__("r10") = d; long result;
    __asm__ volatile("syscall" : "=a"(result) : "a"(nr), "D"(a), "S"(b), "d"(c), "r"(r10) : "rcx", "r11", "memory");
    return result;
}
__attribute__((noreturn)) static void finish(unsigned code) {
    call4(60, code, 0, 0, 0);
    for (;;) __asm__ volatile("ud2");
}
static struct dinit_runtime runtime;
#define graph (runtime.graph)
#define controllers (runtime.controllers)
static const unsigned char manifest_text[] =
    "[service]\nname=policy-test-a\nspawn=elf:/system/tests/private_managed_probe.elf\n"
    "[service]\nname=policy-test-b\nspawn=elf:/system/tests/private_managed_probe.elf\ndeps=policy-test-a\nrestart=on-fail\n"
    "[service]\nname=policy-test-bad\nspawn=elf:/system/tests/absent-policy-test.elf\n"
    "[service]\nname=policy-test-blocked\nspawn=elf:/system/tests/private_managed_probe.elf\ndeps=policy-test-bad\n";
static const char *const names[] = {"policy-test-a", "policy-test-b", "policy-test-bad", "policy-test-blocked"};
static const char path[] = "/system/tests/private_managed_probe.elf";
static size_t length(const char *p) { size_t n=0; while (p[n]) ++n; return n; }
__attribute__((noreturn)) void _start(void) {
    struct dinit_kernel k; struct dinit_config_io io;
    dinit_private_kernel(&k); dinit_private_config_io(&io);
    /* Explicit grants come from the trusted test harness, not the manifest. */
    const struct dinit_runtime_options options[4]={
        {.name="policy-test-b",.name_len=13,.image_path=path,.image_path_len=sizeof(path)-1,.caps=(1u<<10),.max_failures=1},
        {.name="policy-test-a",.name_len=13,.image_path=path,.image_path_len=sizeof(path)-1,.max_failures=1},
        {.name="policy-test-bad",.name_len=15,.image_path="/system/tests/absent-policy-test.elf",.image_path_len=sizeof("/system/tests/absent-policy-test.elf")-1,.max_failures=1},
        {.name="policy-test-blocked",.name_len=19,.image_path=path,.image_path_len=sizeof(path)-1,.max_failures=1}};
    if (dinit_runtime_prepare(&runtime,&io,manifest_text,sizeof(manifest_text)-1,options,4) ||
        !runtime.config_generation || runtime.init.count!=2 || runtime.manifest.count!=4 ||
        controllers[0].service.desired.caps!=0 || controllers[1].service.desired.caps!=(1u<<10)) finish(1);
    if (dinit_private_heartbeat()) finish(2);
    enum dinit_runtime_result result=DINIT_RUNTIME_IDLE; size_t service_index=0;
    for (unsigned i=0;i<1000000 && result!=DINIT_RUNTIME_BOOT_FAILED;++i) {
        int64_t now=dinit_private_time_ms(); if (now<0) finish(5);
        result=dinit_runtime_step(&runtime,&k,0,(uint64_t)now,&service_index);
        if (result==DINIT_RUNTIME_ERROR || result==DINIT_RUNTIME_BOOTED) finish(6);
        if ((i & 0xfff)==0 && dinit_private_heartbeat()) finish(7);
        __asm__ volatile("pause");
    }
    if (result!=DINIT_RUNTIME_BOOT_FAILED || runtime.phase!=DINIT_RUNTIME_DEGRADED || graph.nodes[0].state!=DINIT_GRAPH_OK ||
        graph.nodes[1].state!=DINIT_GRAPH_OK || graph.nodes[2].state!=DINIT_GRAPH_FAILED ||
        graph.nodes[3].state!=DINIT_GRAPH_BLOCKED || !controllers[0].service.pid || !controllers[1].service.pid) finish(8);
    struct dinit_runtime_status view; struct dinit_runtime_service_status service_view;
    if (dinit_runtime_get_status(&runtime,&view) || view.phase!=DINIT_RUNTIME_DEGRADED || view.count!=4 ||
        dinit_runtime_get_service_status(&runtime,3,&service_view) ||
        service_view.boot_state!=DINIT_GRAPH_BLOCKED || service_view.phase!=DINIT_IDLE) finish(30);
    int64_t observed_now=dinit_private_time_ms();
    if (observed_now<0 || dinit_runtime_step(&runtime,&k,0,(uint64_t)observed_now,&service_index)!=DINIT_RUNTIME_IDLE || service_index!=0) finish(17);
    /* Reconstruct a controller and adopt the existing process, proving that
     * this path does not submit a duplicate start in this simple case. */
    struct dinit_controller recovered={0};
    recovered.name=names[0]; recovered.name_len=length(names[0]);
    recovered.service.desired=(struct dinit_identity){path,sizeof(path)-1,0,0}; recovered.service.max_failures=1;
    if (dinit_controller_step(&recovered,&k,(uint64_t)dinit_private_time_ms())!=DINIT_STEP_PROGRESS ||
        recovered.service.pid!=controllers[0].service.pid || recovered.service.phase!=DINIT_RUNNING) finish(9);
    /* Observe a real private process and keep the service whose dependency
     * failed from submitting a start during post-bootstrap reconciliation. */
    struct dinit_fleet_entry entries[4]={{&recovered,0},{&controllers[1],0},
        {&controllers[2],0},{&controllers[3],0}};
    struct dinit_fleet fleet={.entries=entries,.count=4,.dependencies=&graph}; size_t observed=99;
    if (dinit_fleet_step(&fleet,&k,0,(uint64_t)dinit_private_time_ms(),&observed)!=DINIT_FLEET_IDLE || observed!=0) finish(15);
    fleet.next=3;
    if (dinit_fleet_step(&fleet,&k,0,(uint64_t)dinit_private_time_ms(),&observed)!=DINIT_FLEET_WAIT_DEPENDENCY || observed!=3 ||
        controllers[3].service.phase!=DINIT_IDLE) finish(16);
    /* Check the dependency guard with real ABI observations. Separate local
     * controllers do not own or submit operations to the live runtime here. */
    struct dinit_boot_graph pair; dinit_graph_init(&pair); size_t a,b;
    if (dinit_graph_add(&pair,names[0],length(names[0]),&a) ||
        dinit_graph_add(&pair,names[1],length(names[1]),&b) ||
        dinit_graph_depend(&pair,b,a) || dinit_graph_finalize(&pair)) finish(32);
    struct dinit_controller ca=recovered, cb=controllers[1];
    ca.service.phase=DINIT_BACKOFF; cb.service.phase=DINIT_IDLE; cb.service.pid=0;
    struct dinit_fleet_entry pair_entries[2]={{&ca,0},{&cb,0}};
    struct dinit_fleet guarded={.entries=pair_entries,.count=2,.next=1,.dependencies=&pair};
    if (dinit_fleet_step(&guarded,&k,0,(uint64_t)dinit_private_time_ms(),&observed)!=DINIT_FLEET_WAIT_DEPENDENCY ||
        cb.service.phase!=DINIT_IDLE) finish(32);
    ca=recovered; guarded.next=1;
    if (dinit_fleet_step(&guarded,&k,0,(uint64_t)dinit_private_time_ms(),&observed)!=DINIT_FLEET_PROGRESS ||
        cb.service.phase!=DINIT_RUNNING || cb.service.pid!=controllers[1].service.pid) finish(32);
    /* The delegated service deliberately sends no heartbeat. The monitor
     * must submit a PID-bound stop, consume its completion, and enter backoff. */
    controllers[1].service.max_failures=2;
    struct dinit_monitor_io mio; dinit_private_monitor_io(&mio);
    struct dinit_monitor monitor={.controller=&controllers[1],.timeout_ms=50};
    for (unsigned i=0; i<1000000 && controllers[1].service.phase!=DINIT_BACKOFF; ++i) {
        int64_t now=dinit_private_time_ms(); if (now<0) finish(10);
        enum dinit_monitor_result r=dinit_monitor_step(&monitor,&k,&mio,(uint64_t)now);
        if (r==DINIT_MONITOR_ERROR || r==DINIT_MONITOR_UNCERTAIN || r==DINIT_MONITOR_CONFLICT || r==DINIT_MONITOR_EXHAUSTED) finish(11);
        if ((i & 0xfff)==0 && dinit_private_heartbeat()) finish(12);
        __asm__ volatile("pause");
    }
    if (controllers[1].service.phase!=DINIT_BACKOFF || controllers[1].service.failures!=1 || monitor.stop_token) finish(13);
    /* Explicit stop uses a separate single-owner operation, and must not
     * schedule the service for restart. */
    struct dinit_stop stop={.controller=&controllers[0]};
    enum dinit_stop_result stopped=DINIT_STOP_IDLE;
    for (unsigned i=0;i<500000 && stopped!=DINIT_STOP_DONE;++i) {
        stopped=dinit_stop_step(&stop,&k,&mio);
        if (stopped==DINIT_STOP_ERROR || stopped==DINIT_STOP_UNCERTAIN) finish(14);
        __asm__ volatile("pause");
    }
    if (stopped!=DINIT_STOP_DONE || controllers[0].service.phase!=DINIT_EXITED) finish(14);
    /* Exercise a complete supported runtime lifecycle against the private ABI:
     * prepare, dependency-ordered boot, fleet observation, reverse shutdown. */
    memset(&runtime,0,sizeof(runtime));
    struct dinit_config_io manifest_io; dinit_private_manifest_io(&manifest_io);
    long old_generation=call4(0x44580018,0,0,0,0);
    if (old_generation<=0 || call4(0x44580019,0x100000,0,1,(unsigned long)old_generation)!=-14 ||
        call4(0x44580019,0x100000,0,1,(unsigned long)old_generation+1)!=-116 ||
        call4(0x44580019,0x100000,0,1025,(unsigned long)old_generation)!=-22) finish(27);
    long reload=call4(0x4458001a,0,0,0,0); int32_t reload_status=-1; uint32_t reload_pid=99; int polled=-11;
    if (reload<=0) finish(28);
    for (unsigned i=0;i<500000 && polled==-11;++i) {
        polled=k.poll(k.ctx,(uint64_t)reload,&reload_status,&reload_pid);
        __asm__ volatile("pause");
    }
    if (polled || reload_status || reload_pid || call4(0x44580018,0,0,0,0)<=old_generation ||
        call4(0x44580019,0x100000,0,1,(unsigned long)old_generation)!=-116) finish(29);
    const struct dinit_runtime_options healthy_options[2]={
        {.name="policy-runtime-b",.name_len=16,.image_path=path,.image_path_len=sizeof(path)-1,.max_failures=3},
        {.name="policy-runtime-a",.name_len=16,.image_path=path,.image_path_len=sizeof(path)-1,.max_failures=2}};
    if (dinit_runtime_prepare_snapshots(&runtime,&io,&manifest_io,healthy_options,2) ||
        runtime.manifest_generation<=(uint64_t)old_generation ||
        controllers[0].service.max_failures!=2 || controllers[1].service.max_failures!=3) finish(18);
    result=DINIT_RUNTIME_IDLE;
    for (unsigned i=0;i<1000000 && result!=DINIT_RUNTIME_BOOTED;++i) {
        int64_t now=dinit_private_time_ms(); if (now<0) finish(19);
        result=dinit_runtime_step(&runtime,&k,&mio,(uint64_t)now,&service_index);
        if (result==DINIT_RUNTIME_ERROR || result==DINIT_RUNTIME_BOOT_FAILED) finish(20);
        if ((i & 0xfff)==0 && dinit_private_heartbeat()) finish(21);
        __asm__ volatile("pause");
    }
    if (result!=DINIT_RUNTIME_BOOTED || runtime.phase!=DINIT_RUNTIME_ACTIVE ||
        !controllers[0].service.pid || !controllers[1].service.pid) finish(22);
    if (dinit_runtime_get_status(&runtime,&view) || view.phase!=DINIT_RUNTIME_ACTIVE || view.count!=2 ||
        view.manifest_generation!=runtime.manifest_generation ||
        dinit_runtime_get_service_status(&runtime,1,&service_view) ||
        service_view.phase!=DINIT_RUNNING || service_view.pid!=controllers[1].service.pid ||
        service_view.boot_state!=DINIT_GRAPH_OK || service_view.dependencies!=1) finish(31);
    if (dinit_runtime_shutdown(&runtime)) finish(22);
    result=DINIT_RUNTIME_IDLE;
    for (unsigned i=0;i<1000000 && result!=DINIT_RUNTIME_SHUTDOWN_COMPLETE;++i) {
        int64_t now=dinit_private_time_ms(); if (now<0) finish(23);
        result=dinit_runtime_step(&runtime,&k,&mio,(uint64_t)now,&service_index);
        if (result==DINIT_RUNTIME_ERROR || result==DINIT_RUNTIME_SERVICE_UNCERTAIN) finish(24);
        if ((i & 0xfff)==0 && dinit_private_heartbeat()) finish(25);
        __asm__ volatile("pause");
    }
    if (result!=DINIT_RUNTIME_SHUTDOWN_COMPLETE || runtime.phase!=DINIT_RUNTIME_STOPPED ||
        controllers[0].service.phase!=DINIT_EXITED || controllers[1].service.phase!=DINIT_EXITED) finish(26);
    finish(0);
}
