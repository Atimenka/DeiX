#include "runtime.h"
#include "mount_policy.h"

enum { INVALID=-22, UNSUPPORTED=-95, BUSY=-16 };
#define HEARTBEAT (UINT64_C(1)<<10)
#define DELEGABLE ((UINT64_C(1)<<7)|(UINT64_C(1)<<8)|(UINT64_C(1)<<9)|HEARTBEAT|(UINT64_C(1)<<12))
#define NO_INDEX ((size_t)-1)
static int prepare_failed(struct dinit_runtime *r,int error) { r->phase=DINIT_RUNTIME_FAULT; return error; }
static int equal_bytes(const char *a,size_t alen,const char *b,size_t blen) {
    if (!a || !b || !alen || alen!=blen) return 0;
    for (size_t i=0;i<alen;++i) if (a[i]!=b[i]) return 0;
    return 1;
}
int dinit_runtime_prepare(struct dinit_runtime *r, const struct dinit_config_io *io,
    const unsigned char *text,size_t len,const struct dinit_runtime_options *options,size_t n) {
    if (!r || r->phase!=DINIT_RUNTIME_EMPTY) return BUSY;
    if (!io || !text || !len || len>DINIT_MANIFEST_MAX_BYTES || !options) return prepare_failed(r,INVALID);
    int rc=dinit_config_read(io,r->config_bytes,sizeof(r->config_bytes),&r->config_len,&r->config_generation);
    if (rc) return prepare_failed(r,rc);
    rc=dinit_parse_init(r->config_bytes,r->config_len,&r->init);
    if (rc) return prepare_failed(r,rc);
    for (size_t i=0;i<r->init.count;++i) {
        const struct dinit_init_command *c=&r->init.commands[i];
        if (c->kind!=DINIT_INIT_MOUNT) return prepare_failed(r,UNSUPPORTED);
        if (dinit_mount_check(r->config_bytes,r->config_len,c)!=DINIT_MOUNT_ALLOWED) return prepare_failed(r,INVALID);
    }
    for (size_t i=0;i<len;++i) r->manifest_bytes[i]=text[i];
    r->manifest_len=len;
    rc=dinit_manifest_parse(r->manifest_bytes,len,&r->manifest);
    if (rc) return prepare_failed(r,rc);
    if (n!=r->manifest.count) return prepare_failed(r,INVALID);
    rc=dinit_manifest_plan(r->manifest_bytes,len,&r->manifest,&r->graph,r->controllers,DINIT_MANIFEST_MAX_SERVICES);
    if (rc) return prepare_failed(r,rc);
    for (size_t i=0;i<n;++i) {
        const struct dinit_controller *c=&r->controllers[i];
        const struct dinit_runtime_options *grant=0;
        /* Names in a valid manifest are unique. Require exactly one trusted
         * grant per name; do not transfer authority when entries are reordered. */
        for (size_t j=0;j<n;++j) if (equal_bytes(options[j].name,options[j].name_len,c->name,c->name_len)) {
            if (grant) return prepare_failed(r,INVALID);
            grant=&options[j];
        }
        if (!grant ||
            !equal_bytes(grant->image_path,grant->image_path_len,c->service.desired.path,c->service.desired.path_len) ||
            (grant->caps & ~DELEGABLE) || grant->monitor_heartbeat<0 || grant->monitor_heartbeat>1 ||
            (grant->monitor_heartbeat && (!(grant->caps & HEARTBEAT) || !r->manifest.services[i].deadline_ms)))
            return prepare_failed(r,INVALID);
        r->controllers[i].service.desired.caps=grant->caps;
        r->controllers[i].service.max_failures=grant->max_failures;
        r->monitors[i]=(struct dinit_monitor){.controller=&r->controllers[i],.timeout_ms=r->manifest.services[i].deadline_ms};
        r->entries[i]=(struct dinit_fleet_entry){.controller=&r->controllers[i],
            .monitor=grant->monitor_heartbeat ? &r->monitors[i] : 0};
    }
    r->boot=(struct dinit_boot_supervisor){&r->graph,r->controllers,n};
    r->fleet=(struct dinit_fleet){.entries=r->entries,.count=n,.dependencies=&r->graph};
    r->shutdown_index=NO_INDEX; r->shutdown_remaining=0; r->have_time=0;
    r->phase=DINIT_RUNTIME_BOOT; return 0;
}
int dinit_runtime_prepare_snapshots(struct dinit_runtime *r,const struct dinit_config_io *init_io,
    const struct dinit_config_io *manifest_io,const struct dinit_runtime_options *options,size_t n) {
    if (!r || r->phase!=DINIT_RUNTIME_EMPTY) return BUSY;
    if (!init_io || !init_io->generation || !manifest_io || !manifest_io->generation)
        return prepare_failed(r,INVALID);
    /* Generations are monotonic and never reused. Check both after reading and
     * planning so the two snapshots were simultaneously current at some point.
     * This is not a transaction that updates the two sources together. */
    for (unsigned attempt=0;attempt<3;++attempt) {
        size_t len=0; uint64_t generation=0;
        int rc=dinit_config_read(manifest_io,r->manifest_bytes,sizeof(r->manifest_bytes),&len,&generation);
        if (rc) return prepare_failed(r,rc);
        rc=dinit_runtime_prepare(r,init_io,r->manifest_bytes,len,options,n);
        if (rc) return rc;
        int64_t manifest_now=manifest_io->generation(manifest_io->ctx);
        if (manifest_now<=0) return prepare_failed(r,manifest_now<0 ? (int)manifest_now : -5);
        int64_t init_now=init_io->generation(init_io->ctx);
        if (init_now<=0) return prepare_failed(r,init_now<0 ? (int)init_now : -5);
        if ((uint64_t)manifest_now==generation && (uint64_t)init_now==r->config_generation) {
            r->manifest_generation=generation;
            return 0;
        }
        /* Nothing has been started yet. Rebuild all owned state on the next
         * attempt; callers must not concurrently step or inspect this object. */
        r->phase=DINIT_RUNTIME_EMPTY;
    }
    return prepare_failed(r,-116);
}
int dinit_runtime_shutdown(struct dinit_runtime *r) {
    if (!r || r->phase!=DINIT_RUNTIME_ACTIVE || !r->fleet.count || r->fleet.count>DINIT_FLEET_MAX) return BUSY;
    for (size_t i=0;i<r->fleet.count;++i) {
        const struct dinit_service *s=&r->controllers[i].service;
        const struct dinit_monitor *m=r->entries[i].monitor;
        if (s->phase!=DINIT_RUNNING || !s->pid || (m && (m->stop_token || m->uncertain))) return BUSY;
    }
    r->shutdown_remaining=r->fleet.count==64 ? UINT64_MAX : (UINT64_C(1)<<r->fleet.count)-1;
    r->shutdown_index=NO_INDEX;
    r->phase=DINIT_RUNTIME_SHUTTING_DOWN; return 0;
}
static enum dinit_runtime_result shutdown_step(struct dinit_runtime *r,const struct dinit_kernel *k,
    const struct dinit_monitor_io *io,size_t *index) {
    if (!r->shutdown_remaining) { r->phase=DINIT_RUNTIME_STOPPED; return DINIT_RUNTIME_SHUTDOWN_COMPLETE; }
    if (r->shutdown_index==NO_INDEX) {
        size_t best=NO_INDEX;
        for (size_t i=0;i<r->fleet.count;++i) if (r->shutdown_remaining & (UINT64_C(1)<<i)) {
            if (best==NO_INDEX || r->graph.nodes[i].wave>r->graph.nodes[best].wave) best=i;
        }
        if (best==NO_INDEX) { r->phase=DINIT_RUNTIME_FAULT; return DINIT_RUNTIME_ERROR; }
        r->shutdown_index=best;
        r->stopping=(struct dinit_stop){.controller=&r->controllers[best]};
    }
    *index=r->shutdown_index;
    switch (dinit_stop_step(&r->stopping,k,io)) {
        case DINIT_STOP_IDLE: return DINIT_RUNTIME_IDLE;
        case DINIT_STOP_PROGRESS: return DINIT_RUNTIME_PROGRESS;
        case DINIT_STOP_UNCERTAIN: return DINIT_RUNTIME_SERVICE_UNCERTAIN;
        case DINIT_STOP_DONE:
            r->shutdown_remaining &= ~(UINT64_C(1)<<r->shutdown_index);
            r->shutdown_index=NO_INDEX;
            if (!r->shutdown_remaining) { r->phase=DINIT_RUNTIME_STOPPED; return DINIT_RUNTIME_SHUTDOWN_COMPLETE; }
            return DINIT_RUNTIME_PROGRESS;
        default: return DINIT_RUNTIME_ERROR;
    }
}
enum dinit_runtime_result dinit_runtime_step(struct dinit_runtime *r,const struct dinit_kernel *k,
    const struct dinit_monitor_io *io,uint64_t now,size_t *index) {
    if (!r || !k || !index || (r->have_time && now<r->last_now)) return DINIT_RUNTIME_ERROR;
    if (r->phase!=DINIT_RUNTIME_BOOT && r->phase!=DINIT_RUNTIME_ACTIVE &&
        r->phase!=DINIT_RUNTIME_DEGRADED && r->phase!=DINIT_RUNTIME_SHUTTING_DOWN) return DINIT_RUNTIME_ERROR;
    r->have_time=1; r->last_now=now; *index=NO_INDEX;
    if (r->phase==DINIT_RUNTIME_BOOT) {
        switch (dinit_boot_step(&r->boot,k,now)) {
            case DINIT_BOOT_IDLE: return DINIT_RUNTIME_IDLE;
            case DINIT_BOOT_PROGRESS: return DINIT_RUNTIME_PROGRESS;
            case DINIT_BOOT_COMPLETE: r->phase=DINIT_RUNTIME_ACTIVE; return DINIT_RUNTIME_BOOTED;
            case DINIT_BOOT_FAILED: r->phase=DINIT_RUNTIME_DEGRADED; return DINIT_RUNTIME_BOOT_FAILED;
            default: r->phase=DINIT_RUNTIME_FAULT; return DINIT_RUNTIME_ERROR;
        }
    }
    if (r->phase==DINIT_RUNTIME_SHUTTING_DOWN) return shutdown_step(r,k,io,index);
    switch (dinit_fleet_step(&r->fleet,k,io,now,index)) {
        case DINIT_FLEET_IDLE: return DINIT_RUNTIME_IDLE;
        case DINIT_FLEET_PROGRESS: return DINIT_RUNTIME_PROGRESS;
        case DINIT_FLEET_CONFLICT: return DINIT_RUNTIME_SERVICE_CONFLICT;
        case DINIT_FLEET_EXHAUSTED: return DINIT_RUNTIME_SERVICE_EXHAUSTED;
        case DINIT_FLEET_UNCERTAIN: return DINIT_RUNTIME_SERVICE_UNCERTAIN;
        case DINIT_FLEET_WAIT_DEPENDENCY: return DINIT_RUNTIME_WAIT_DEPENDENCY;
        default: return DINIT_RUNTIME_ERROR;
    }
}
