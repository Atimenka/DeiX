/* CI-only private ELF integration test for experimental Dinit policy. It is
 * not a replacement supervisor and never runs in a production image. */
#include "../system/dinit/boot_supervisor.h"
#include "../system/dinit/fleet.h"
#include "../system/dinit/private_abi.h"
#include "../system/dinit/init_config.h"
#include "../system/dinit/manifest_plan.h"
#include "../system/dinit/mount_policy.h"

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
static unsigned char config[8192];
static struct dinit_init_config parsed;
static struct dinit_manifest manifest;
static struct dinit_boot_graph graph;
static const unsigned char manifest_text[] =
    "[service]\nname=policy-test-a\nspawn=elf:/system/tests/private_managed_probe.elf\n"
    "[service]\nname=policy-test-b\nspawn=elf:/system/tests/private_managed_probe.elf\ndeps=policy-test-a\nrestart=on-fail\n"
    "[service]\nname=policy-test-bad\nspawn=elf:/system/tests/absent-policy-test.elf\n"
    "[service]\nname=policy-test-blocked\nspawn=elf:/system/tests/private_managed_probe.elf\ndeps=policy-test-bad\n";
static struct dinit_controller controllers[4];
static const char *const names[] = {"policy-test-a", "policy-test-b", "policy-test-bad", "policy-test-blocked"};
static const char path[] = "/system/tests/private_managed_probe.elf";
static size_t length(const char *p) { size_t n=0; while (p[n]) ++n; return n; }
static int stop_service(const struct dinit_kernel *k, unsigned index) {
    struct dinit_service *s=&controllers[index].service;
    if (!s->pid) return -1;
    long token=call4(0x44580009, (unsigned long)names[index], length(names[index]), s->pid, 0);
    if (token <= 0) return -1;
    for (unsigned i=0; i<500000; ++i) {
        int32_t result=0; uint32_t pid=0;
        int r=k->poll(k->ctx,(uint64_t)token,&result,&pid);
        if (r==0) return result == 0 && pid == s->pid ? 0 : -1;
        if (r!=-11) return -1;
        __asm__ volatile("pause");
    }
    return -1;
}
__attribute__((noreturn)) void _start(void) {
    struct dinit_kernel k; struct dinit_config_io io;
    dinit_private_kernel(&k); dinit_private_config_io(&io);
    size_t len=0; uint64_t gen=0;
    if (dinit_config_read(&io,config,sizeof(config),&len,&gen) || !gen ||
        dinit_parse_init(config,len,&parsed) || parsed.count != 2) finish(1);
    if (dinit_mount_check(config,len,&parsed.commands[0])!=DINIT_MOUNT_ALLOWED ||
        dinit_mount_check(config,len,&parsed.commands[1])!=DINIT_MOUNT_ALLOWED ||
        dinit_private_heartbeat()) finish(2);
    if (dinit_manifest_parse(manifest_text,sizeof(manifest_text)-1,&manifest) || manifest.count!=4 ||
        dinit_manifest_plan(manifest_text,sizeof(manifest_text)-1,&manifest,&graph,controllers,4)) finish(3);
    /* Explicit grant from the test harness, never inferred from the manifest. */
    controllers[1].service.desired.caps=(1u<<10);
    for (size_t i=0;i<4;++i) controllers[i].service.max_failures=1;
    struct dinit_boot_supervisor boot={&graph,controllers,4};
    enum dinit_boot_result result=DINIT_BOOT_IDLE;
    for (unsigned i=0;i<1000000 && result!=DINIT_BOOT_FAILED;++i) {
        int64_t now=dinit_private_time_ms(); if (now<0) finish(5);
        result=dinit_boot_step(&boot,&k,(uint64_t)now);
        if (result==DINIT_BOOT_ERROR || result==DINIT_BOOT_COMPLETE) finish(6);
        if ((i & 0xfff)==0 && dinit_private_heartbeat()) finish(7);
        __asm__ volatile("pause");
    }
    if (result!=DINIT_BOOT_FAILED || graph.nodes[0].state!=DINIT_GRAPH_OK ||
        graph.nodes[1].state!=DINIT_GRAPH_OK || graph.nodes[2].state!=DINIT_GRAPH_FAILED ||
        graph.nodes[3].state!=DINIT_GRAPH_BLOCKED || !controllers[0].service.pid || !controllers[1].service.pid) finish(8);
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
    if (stop_service(&k,0)) finish(14);
    finish(0);
}
