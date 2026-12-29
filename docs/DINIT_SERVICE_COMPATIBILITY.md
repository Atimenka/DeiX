# Nano-Core service compatibility inventory

This is a support decision for the current experimental Dinit boundary, not a
completed migration. The kernel Dinit and Nano-Core path must remain in place
until equivalent behaviour and recovery are demonstrated.

## Current built-in manifest

`src/nanocore/manifests.rs::builtin` describes three kernel scheduler tasks,
with dependency order `hb-monitor` → `ipc-drain` → `log-report`:

| Service | `spawn` function | Restart / deadline | Current role |
| --- | --- | --- | --- |
| `hb-monitor` | `proc:nanocore_hb_monitor` | always / 10000 ms | Poll heartbeat tracker and request restarts. |
| `ipc-drain` | `proc:nanocore_ipc_drain` | on-fail / 15000 ms | Consume `nc-log` and write serial output. |
| `log-report` | `proc:nanocore_log_report` | never / 30000 ms | Send periodic messages to `nc-cmd`. |

`src/nanocore/orchestrator.rs::spawn_proc_task` dispatches exactly these named
functions via `sched::spawn`; an unknown name fails. Those are kernel tasks,
not isolated processes with managed PIDs. A parsed `proc:` record is **not**
proof that the experimental Dinit can execute it: `dinit_manifest_plan` rejects
it with `-95`. The current `cmd:` implementation passes the suffix as an image
path to `process::spawn`/`exec`; it is not a general command-line interpreter.

## Execution boundary and decision

* **Private ELF:** the experimental plan accepts `elf:` or `cmd:` static ELF
  paths under `/system/services/` (and `/system/tests/` in test builds), with
  trusted explicitly bound capabilities. This is only a supported subset.
* **`proc:` tasks:** unsupported by the experimental Dinit. Do not expose an
  arbitrary kernel-function dispatch to a private process. Preserve current
  kernel behaviour while designing either dedicated userspace replacements or
  a narrowly authorized Core operation for each remaining kernel function.
  Each replacement needs explicit identity, lifecycle, IPC, heartbeat,
  ordering, denial and recovery tests before the old task can be removed.
* **Legacy MEX:** existing `process::exec` uses a fixed shared non-PIC region,
  so only one MEX image may occupy it at a time. Private service execution
  (`exec_private`) rejects both `.mex` paths and images recognized as MEX;
  renaming an image does not authorize it. The experimental planner also
  rejects `.mex` paths. Do not route private services into the legacy shared
  mapping just to make a manifest pass. A compatibility design needs explicit
  isolation, concurrency, authority and lifecycle decisions and tests; until
  then this is unsupported, not silently emulated.

The prototype's DAG, start/stop and restart behaviour differs from Nano-Core in
important details. It is not yet a drop-in replacement; `proc:`, MEX, session,
CLI, mount, recovery and full dependency semantics remain release blockers.
`tools/dinit_manifest_plan_tests.c` checks rejection of `proc:` and MEX paths;
that host test does not validate real service execution or production boot.
