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
/* Validate an existing borrowed pointer and require it to retain the same
 * offset in the staged owned buffer. uintptr arithmetic avoids comparing or
 * subtracting pointers from unrelated objects. */
static int same_offset(const unsigned char *a,const char *ap,const unsigned char *b,const char *bp,
                       size_t len,size_t bytes) {
    uintptr_t aa=(uintptr_t)a, ab=(uintptr_t)ap, ba=(uintptr_t)b, bb=(uintptr_t)bp;
    if (!ap || !bp || ab<aa || bb<ba) return 0;
    uintptr_t ao=ab-aa, bo=bb-ba;
    return ao==bo && ao<=len && bytes<=len-(size_t)ao;
}
static int unchanged_bytes(const unsigned char *a,const unsigned char *b,size_t len) {
    for (size_t i=0;i<len;++i) if (a[i]!=b[i]) return 0;
    return 1;
}
int dinit_runtime_reload(struct dinit_runtime *r,struct dinit_runtime *staged,
    const struct dinit_config_io *init_io,const struct dinit_config_io *manifest_io,
    const struct dinit_runtime_options *options,size_t n) {
    if (!r || !staged) return INVALID;
    uintptr_t a=(uintptr_t)r, b=(uintptr_t)staged;
    if ((a<=b && b-a<sizeof(*r)) || (b<a && a-b<sizeof(*r))) return INVALID;
    if (r->phase!=DINIT_RUNTIME_ACTIVE || staged->phase!=DINIT_RUNTIME_EMPTY ||
        !r->fleet.count || r->fleet.count>DINIT_MANIFEST_MAX_SERVICES ||
        r->fleet.count!=r->manifest.count || !r->graph.finalized ||
        r->graph.count!=r->fleet.count || r->fleet.entries!=r->entries ||
        r->fleet.dependencies!=&r->graph) return BUSY;
    size_t count=r->fleet.count;
    for (size_t i=0;i<count;++i) {
        const struct dinit_service *s=&r->controllers[i].service;
        const struct dinit_monitor *m=r->entries[i].monitor;
        if (r->entries[i].controller!=&r->controllers[i] || s->phase!=DINIT_RUNNING || !s->pid || s->token ||
            (m && (m!=&r->monitors[i] || m->controller!=&r->controllers[i] || m->stop_token || m->uncertain))) return BUSY;
    }
    int rc=dinit_runtime_prepare_snapshots(staged,init_io,manifest_io,options,n);
    if (rc) return rc;
    /* Reject an older source or accidentally switching to a stale provider.
     * As with prepare_snapshots, generation values are meaningful only for the
     * same monotonic, non-reusing source. */
    if (staged->config_generation<r->config_generation || staged->manifest_generation<r->manifest_generation)
        return -116;
    if (r->config_len>sizeof(r->config_bytes) || r->manifest_len>sizeof(r->manifest_bytes)) return INVALID;
    if (r->manifest_generation && staged->manifest_generation==r->manifest_generation &&
        (r->manifest_len!=staged->manifest_len || !unchanged_bytes(r->manifest_bytes,staged->manifest_bytes,r->manifest_len)))
        return -116;
    if (r->config_len!=staged->config_len || r->manifest_len!=staged->manifest_len ||
        count!=staged->manifest.count || !unchanged_bytes(r->config_bytes,staged->config_bytes,r->config_len))
        return UNSUPPORTED;
    for (size_t i=0;i<count;++i) {
        const struct dinit_controller *old=&r->controllers[i], *next=&staged->controllers[i];
        const struct dinit_identity *oi=&old->service.desired, *ni=&next->service.desired;
        const struct dinit_graph_node *og=&r->graph.nodes[i], *ng=&staged->graph.nodes[i];
        if (!equal_bytes(old->name,old->name_len,next->name,next->name_len) ||
            !equal_bytes(oi->path,oi->path_len,ni->path,ni->path_len) || oi->uid!=ni->uid || oi->caps!=ni->caps ||
            !same_offset(r->manifest_bytes,old->name,staged->manifest_bytes,next->name,r->manifest_len,old->name_len) ||
            !same_offset(r->manifest_bytes,oi->path,staged->manifest_bytes,ni->path,r->manifest_len,oi->path_len) ||
            og->name!=old->name || ng->name!=next->name || og->name_len!=old->name_len ||
            ng->name_len!=next->name_len || og->dependencies!=ng->dependencies || og->wave!=ng->wave ||
            (!!r->entries[i].monitor != !!staged->entries[i].monitor)) return UNSUPPORTED;
    }
    /* All checks finished before the first write. Name and path pointers stay
     * valid because their offsets and bytes have been proved unchanged. */
    for (size_t i=0;i<r->manifest_len;++i) r->manifest_bytes[i]=staged->manifest_bytes[i];
    r->manifest=staged->manifest;
    for (size_t i=0;i<count;++i) {
        r->controllers[i].service.policy=staged->controllers[i].service.policy;
        r->controllers[i].service.max_failures=staged->controllers[i].service.max_failures;
        r->monitors[i].timeout_ms=staged->monitors[i].timeout_ms;
    }
    r->config_generation=staged->config_generation;
    r->manifest_generation=staged->manifest_generation;
    return 0;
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

/* Inspection is deliberately local: recorded state can already be stale in
 * the kernel. Reject overlap so even an error cannot corrupt the runtime. */
static int status_disjoint(const struct dinit_runtime *r,const void *out,size_t size) {
    if (!r || !out) return 0;
    uintptr_t a=(uintptr_t)r,b=(uintptr_t)out;
    return a<=b ? b-a>=sizeof(*r) : a-b>=size;
}
static int status_count(const struct dinit_runtime *r,size_t *count) {
    if (r->phase==DINIT_RUNTIME_EMPTY || r->phase==DINIT_RUNTIME_FAULT) { *count=0; return 0; }
    if (r->phase<DINIT_RUNTIME_BOOT || r->phase>DINIT_RUNTIME_STOPPED ||
        !r->fleet.count || r->fleet.count>DINIT_MANIFEST_MAX_SERVICES ||
        r->manifest_len>sizeof(r->manifest_bytes) || r->manifest.count!=r->fleet.count ||
        !r->graph.finalized || r->graph.count!=r->fleet.count ||
        r->fleet.entries!=r->entries || r->fleet.dependencies!=&r->graph) return INVALID;
    if (r->phase==DINIT_RUNTIME_SHUTTING_DOWN && r->shutdown_index!=NO_INDEX &&
        (r->shutdown_index>=r->fleet.count || r->stopping.controller!=&r->controllers[r->shutdown_index])) return INVALID;
    *count=r->fleet.count; return 0;
}
int dinit_runtime_get_status(const struct dinit_runtime *r,struct dinit_runtime_status *out) {
    if (!status_disjoint(r,out,sizeof(*out))) return INVALID;
    size_t count; int rc=status_count(r,&count); if (rc) return rc;
    struct dinit_runtime_status result={.phase=r->phase,.count=count};
    /* A failed or absent preparation does not yield a committed snapshot. */
    if (count) {
        result.config_generation=r->config_generation; result.manifest_generation=r->manifest_generation;
        result.last_now=r->last_now; result.have_time=r->have_time;
    }
    *out=result; return 0;
}
int dinit_runtime_get_service_status(const struct dinit_runtime *r,size_t index,
                                    struct dinit_runtime_service_status *out) {
    if (!status_disjoint(r,out,sizeof(*out))) return INVALID;
    size_t count; int rc=status_count(r,&count); if (rc) return rc;
    if (index>=count) return -2;
    const struct dinit_controller *c=&r->controllers[index];
    const struct dinit_service *s=&c->service;
    const struct dinit_graph_node *node=&r->graph.nodes[index];
    const struct dinit_monitor *m=r->entries[index].monitor;
    uintptr_t base=(uintptr_t)r->manifest_bytes, name=(uintptr_t)c->name;
    if (!c->name || name<base || name-base>r->manifest_len ||
        !c->name_len || c->name_len>DINIT_GRAPH_NAME_MAX ||
        c->name_len>r->manifest_len-(size_t)(name-base) ||
        r->entries[index].controller!=c || node->name!=c->name || node->name_len!=c->name_len ||
        node->state>DINIT_GRAPH_BLOCKED || s->phase<DINIT_IDLE || s->phase>DINIT_VERIFY_CONFLICT ||
        s->policy<DINIT_ON_FAILURE || s->policy>DINIT_NEVER ||
        (m && (m!=&r->monitors[index] || m->controller!=c))) return INVALID;
    struct dinit_runtime_service_status result={0};
    for (size_t i=0;i<c->name_len;++i) result.name[i]=c->name[i];
    result.name_len=c->name_len; result.phase=s->phase; result.policy=s->policy;
    result.boot_state=(enum dinit_graph_state)node->state; result.pid=s->pid;
    result.failures=s->failures; result.max_failures=s->max_failures;
    result.retry_at=s->retry_at; result.dependencies=node->dependencies;
    if (s->phase==DINIT_START_PENDING || s->token) result.flags|=DINIT_STATUS_START_PENDING;
    if (m) {
        result.flags|=DINIT_STATUS_MONITOR_ENABLED;
        result.heartbeat_timeout_ms=m->timeout_ms;
        if (m->stop_token) result.flags|=DINIT_STATUS_MONITOR_STOP_PENDING;
        if (m->uncertain) result.flags|=DINIT_STATUS_MONITOR_UNCERTAIN;
    }
    if (r->phase==DINIT_RUNTIME_SHUTTING_DOWN && r->shutdown_index==index) {
        result.flags|=DINIT_STATUS_SHUTDOWN_SELECTED;
        if (r->stopping.token) result.flags|=DINIT_STATUS_SHUTDOWN_STOP_PENDING;
        if (r->stopping.uncertain) result.flags|=DINIT_STATUS_SHUTDOWN_UNCERTAIN;
        if (r->stopping.checking_exit) result.flags|=DINIT_STATUS_SHUTDOWN_CHECKING_EXIT;
    }
    *out=result; return 0;
}
