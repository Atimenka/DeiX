# Dinit ELF: remaining migration and acceptance checklist

This is a plan for the final migration, **not a claim that Dinit has been
separated**. The running Dinit and Nano-Core orchestration policy are still in
Ring 0. There is currently no `/system/kernel/els/dinit/dinit.elf`, no separate
Dinit bootstrap, no Dinit watchdog, and no login gate.

## Mechanisms available now

* A static PIE ELF can be loaded from VFS into a private address space and run
  at CPL3. The process manager records exit and fault status. On supported CPUs,
  private ELF mappings enforce NX and W^X; unsupported CPUs refuse private ELF
  execution. Legacy MEX mappings are not covered by this guarantee.
* Private processes have a restricted ABI (`PROCESS_IPC_V1.md`): authenticated
  bounded mailboxes, boot-config snapshot read, heartbeat, managed service
  lookup, status, live managed-process enumeration and identity metadata,
  heartbeat observation,
  zombie discovery/reap, logging,
  and non-blocking start/stop. A kernel worker performs VFS
  operations. Starts currently allow only `.elf` under `/system/services/`,
  normally create children with zero capabilities, and cannot run legacy MEX.
  A separate explicit grant supports a restricted subset of the manager's
  capabilities (IPC, heartbeat, boot-config read and logging), but not full legacy
  service authority.
* The process table can reserve stable service identities. The existing in-kernel
  Dinit can reattach a surviving, matching managed process. A QEMU-only test
  checks this with a real CPL3 service; this is not Dinit restart recovery.
* `system/etc/init.deix` is the source for both the system-image file and the
  current kernel fallback. The private ABI provides a boot-time snapshot; it
  supports explicit asynchronous refresh. Applying the refreshed content still
  belongs to the future Dinit process.
* The kernel exposes a capability-checked snapshot of the current authenticated
  local login. It is not a full session lifecycle/event protocol or policy.

## Userspace policy prototype

`runtime.{c,h}` now combines the supported components into one owned,
allocation-free supervisor lifecycle: consistent config snapshot and validation,
manifest planning, explicit service capability grants, dependency-ordered
startup, round-robin post-boot monitoring, and reverse-dependency shutdown.
Shutdown requires a fully running fleet and no in-flight monitor stop; uncertain
results fail closed. Host tests cover successful startup/restart/shutdown,
dependency failure, lost stop replies, unsupported inputs and invalid grants.
The test-only private ELF exercises both a degraded startup and a complete
startup/shutdown lifecycle against the actual private ABI. A bounded, versioned
fixed-path manifest snapshot and worker-driven refresh now let the test runtime
read its service policy from the system image rather than embedding it. The
manifest fixture is shipped only in test images. The prepare path now checks
both snapshot generations again after planning and retries boundedly if either
changed. Given the kernel's monotonic non-reused generations, a successful pair
was simultaneously current at some instant; this does not make separate source
updates transactional. An experimental, explicit `dinit_runtime_reload` API
now stages a snapshot pair in separate caller-owned storage, rejects stale or
incompatible inputs and busy/in-flight fleets without mutating the active
runtime, then applies same-layout restart policy, failure limit and heartbeat
deadline changes without changing PIDs or restart history. It assumes exclusive
access and the same monotonic generation domains; it never calls the kernel.
Changes to init bytes, service identities/order, paths, grants, dependencies or
monitor enablement require other reconciliation and are rejected. It does not
actually mount devices, establish readiness, watch sources, or provide a full
live reload. Host tests exercise application, preservation on error, and busy and
incompatible cases; this API is not wired to the private ELF or production.
The runtime is deliberately not installed as production Dinit: it still cannot handle built-in
`proc:` tasks, MEX, mount execution, sessions, CLI, security policy, manager
recovery or login gating. Config mount checks do not mount or authenticate
devices. Options are trusted caller-supplied policy, not inferred from the
manifest. Each grant is bound to a unique exact service name and image path,
independent of ordering; missing, duplicate or mismatched grants fail closed.
Host tests cover generation changes, bounded retries, validation failures and
reordered grants. A test-only private ELF exercises reordered grants through
the private ABI; this is not a production Dinit bootstrap.

The prototype exposes read-only in-process diagnostic views of its recorded
state: runtime phase and snapshot generations, and per-service name, PID,
policy, dependency bits, historical boot state, retry counters and pending or
uncertain operations. Inspection makes no kernel calls, copies names without
returning raw operation tokens, and requires exclusive owner access for a
coherent multi-call view. The process may already have changed: these views
are not health, liveness or readiness guarantees. Names are untrusted bytes, not
terminal-safe strings. Faulted and partially prepared runtimes deliberately
expose no service list. This is neither a CLI nor an IPC protocol, has no access
control and must not be exposed to untrusted clients without a separate design.
Host tests cover empty, booting, active, degraded, stopped, uncertain and invalid
queries; the test-only private ELF also checks active and degraded views.

`system/dinit/reconcile.c` contains an isolated, freestanding-compatible C
prototype for a single managed service. It reconciles exact path/UID/capability
metadata, tracks asynchronous start tokens, handles identity conflicts, and
applies bounded restart backoff. Host tests cover stale tokens, uncertain
snapshots, EEXIST, conflicting identity, timeout and retry exhaustion. The
path comparison is not an image digest, and the code neither controls an actual
service nor persists state across supervisor restarts. It is not part of the
boot image or called by Dinit yet. Further work must connect it to the private
process ABI and reconcile restart history, dependencies and other policy before
it can replace the current in-kernel implementation.

`boot_graph.{c,h}` and `boot_supervisor.{c,h}` add a bounded startup-policy
prototype: stable dependency waves, cycle detection, failure propagation, and
asynchronous controllers. Before starting or adopting from IDLE/BACKOFF the prototype rechecks direct
and transitive prerequisites as Running, not merely Created; before reporting boot complete it
rechecks every recorded PID. Independent work and in-flight requests can still
proceed while another dependency is unavailable. A dependency that never
returns can leave startup waiting indefinitely; there is no recovery here. Host tests exercise ordering, concurrent
starts, adoption, and failed dependencies; `tools/test_dinit_prototypes.sh` runs
all these tests with ASan/UBSan and checks freestanding compilation. These prototypes
are not yet wired to in-kernel task mechanisms, a production ELF,
service readiness protocol, or post-boot monitoring. Running is only a process
state, not proof of service readiness. They do not persist crash history, cover
unknown or reaped zombies across supervisor restarts, or guarantee recovery.
The private worker now atomically refuses to reserve a service name while an
unreaped managed zombie has that name. The prototype detects such a zombie and
fails closed, since the current zombie listing lacks the metadata needed to
verify it. This avoids silently launching over an observed exit but requires
manual recovery and does not preserve restart history. An EEXIST result must
be reconciled against the exact reported PID; if it has disappeared, the
prototype reports a conflict instead of repeatedly submitting starts. Legacy
kernel start behavior is unchanged. A lost start-result token is also treated
as an unresolved conflict: an in-flight worker could still create a process,
so an empty snapshot is not permission to submit a replacement. The kernel
implementation remains authoritative.

The test-only ELF and other private probes target baseline x86-64 with general
registers only. A CI QEMU #UD was traced to a BMI2 `shlx` instruction emitted
by the CI compiler's defaults; relying on the host's CPU features or excluding
SIMD registers alone is insufficient. QEMU must still verify the baseline
build. CI runs 49543590062 and 49543599211 on commit 5f30ecf succeeded,
including the QEMU boot and laptop smoke tests. This validates the test probe
in those virtual machines, not a production Dinit boot or physical hardware.

`manifest.{c,h}` parses a bounded subset of Nano-Core's service manifest and
constructs a dependency graph transactionally. It recognizes the legacy
`proc:` and `cmd:` spawn strings but does not execute them; those mechanisms
still require an appropriately scoped Core interface. Unlike the legacy parser,
this safety-oriented prototype rejects duplicate recognized keys, malformed
recognized values, oversized manifests and duplicate service names instead of
silently accepting them. These differences need an explicit compatibility
policy before switching the live system. `manifest_plan.{c,h}` can turn the
supported private ELF subset into controllers with zero delegated capabilities;
it explicitly rejects built-in tasks, legacy MEX and unsafe image paths. The
current Nano-Core built-ins therefore cannot be switched to this plan yet.
Tests cover the built-in manifest, missing/cyclic dependencies, limits and
deterministic malformed-input cases.

`monitor.{c,h}` adds a userspace heartbeat-policy prototype over the private
ABI. It submits an exact-name-and-PID stop on timeout, consumes the asynchronous
completion before scheduling restart backoff, and fails closed on lost or
inconsistent stop results. Host tests cover saturation, timeout, natural exit
races and stale/unknown results. It does not watch Dinit itself, reconcile
lost requests across a manager restart, or implement manual stop/shutdown.
`fleet.{c,h}` is a bounded round-robin post-bootstrap dispatcher: each step
observes one controller, optionally including its heartbeat monitor, and reports
that service's result without starving others on conflict or uncertainty. An
optional finalized dependency graph holds starts or adoptions from IDLE/BACKOFF
while direct or transitive prerequisites are not observed Running; it continues
to observe existing, in-flight and conflict-verification services.
These are sequential snapshot checks, not readiness or an atomic guarantee
against a prerequisite exiting immediately afterwards. Host tests cover crash/backoff/
restart, missing dependencies, lost stop results, fairness, and invalid or
duplicate entries. The test-only ELF exercises one observation through the real
private ABI. It does not supervise Dinit, stop dependants on later failures,
implement readiness/shutdown, or recover persistent state; callers must consume
and act on individual results. It is not used for production boot.
`stop.{c,h}` adds a single-owner explicit stop operation for a tracked running
service: it waits for the PID-bound worker result or a verified natural exit,
then leaves the controller exited rather than scheduling an automatic restart.
Unknown results and missing status fail closed. It does not cancel a pending
start, adopt an unknown service, order shutdown, or prevent misuse by concurrent
owners. The test-only ELF exercises the operation; it is not a production CLI.
`mount_policy.{c,h}` mirrors the current Vault decisions for `/system` and
`/userdata` and tests invalid input and rejections; it does not perform mounts,
authenticate devices, or replace Core-side enforcement.

For test images only, `tools/private_dinit_policy_test.c` links the actual
freestanding prototype and runs it in a separate private ELF against the real
syscalls: it reads/parses the boot snapshot and a test service manifest, starts two dependent services,
checks an explicitly delegated capability, blocks a dependent after an image
load failure, re-adopts a live service, and exercises heartbeat-timeout policy. The QEMU laptop smoke scenario
requires its success marker. This is a test of individual components, not a
boot-time Dinit replacement; it must not be interpreted as migration completion.
Earlier versions of the probe failed with #UD (exit -6). The test build now
uses baseline x86-64 and `-mgeneral-regs-only`, and host checks reject SIMD and
VEX/EVEX instructions. The subsequent QEMU boot and laptop smoke tests passed.

## Work required before the switch

1. Define the complete versioned Dinit/Core protocol and its capability model:
   service spawn grants and image allowlists, process exit/reap, VFS/config
   reload, time and sleep, device probes, mount validation, kernel event stream,
   security actions, audit/logs, session/login notifications, and CLI requests.
   Give only explicitly scoped rights to Dinit and each service. Preserve the
   existing format and semantics rather than quietly dropping features.
2. Implement a userspace runtime and separately build a real static PIE
   `/system/kernel/els/dinit/dinit.elf`. Port actual policy from
   `src/dinit/{mod,service,user,namespace,mount,audit}.rs` and
   `src/nanocore/{dag,manifests,orchestrator}.rs`: config parsing, dependency
   ordering, service startup/stop/restart/backoff, security event decisions,
   logs, sessions and CLI. Built-in kernel subsystem mechanisms may remain in
   Core, but policy and mutable Dinit supervisor state must not remain there.
   Do not treat a launcher, heartbeat loop, copied file, or PID field as a
   working supervisor.
3. Introduce a Core-owned minimal supervisor lifecycle: launch Dinit in its
   own address space, grant its scoped capabilities, require an authenticated
   bootstrap-ready result and heartbeat, and gate login/user sessions until
   bootstrap succeeds. Core must initialize and offer a bounded recovery path
   even when the ELF is absent, corrupt, exits, stalls or fails bootstrap.
4. On Dinit failure, stop admitting new sessions, apply bounded restart and
   backoff, relaunch the executable and reconcile managed service identities
   with actual process state. Adopt only matching image and authority, do not
   duplicate already-running services, and reconcile stopped/crashed ones using
   Dinit policy. Specify behavior for requests in flight and stale IPC replies.
5. Replace **all** direct kernel `dinit::` callers and the global DINIT object
   with the protocol: boot, desktop tick, CLI, diagnostics, shutdown, session
   registration and security events. Account for Nano-Core's independent
   boot/dependency policy rather than leaving it duplicated in the kernel.
   Remove the old implementation only after equivalent behavior is tested.
6. Complete the memory-protection and user-copy audit beyond the current private
   ELF NX/W^X and validated-copy mechanisms,
   prevent capability escalation and ensure no shared kernel/user writable
   mappings. Audit syscall context, IRQ locks, task and page-table lifetime,
   bounded queues, cancellation and denial-of-service limits.

## Required evidence for completion

* Build/image tests inspect the exact ELS path and verify the ELF is executed
  in CPL3 with its own CR3, cannot access kernel/other process memory, and
  cannot invoke unauthorized operations. Check missing/corrupt ELF and absent
  permissions fail closed without falsely reporting a successful bootstrap.
* QEMU tests cover normal bootstrap and login, failed bootstrap and login gate,
  Dinit crash and heartbeat timeout, bounded restart, Core-only recovery, and
  reconciliation with a running service (no duplicate starts), a stopped
  service, and a failed dependency. Include in-flight requests, queue saturation,
  stale replies, and failures while loading a service.
* Regression tests cover init parsing/reload, service lifecycle and backoff,
  dependency ordering, audit/security events, session/CLI behavior, boot chain,
  filesystem image format and recovery after restart.
* Physical ASUS input/display and actual NVIDIA acceleration remain separate
  hardware validation/development tasks; QEMU or a framebuffer does not prove
  they work or that GPU acceleration exists. A test image is copied as a file
  onto the existing Ventoy stick; it must never require reformatting it.
