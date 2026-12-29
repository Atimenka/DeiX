#!/usr/bin/env bash
# Host tests for experimental freestanding Dinit policy components.
# These do not execute a DeiX image or prove Dinit migration is complete.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cc=${CC:-gcc}
flags=(-std=c11 -Wall -Wextra -Werror -g -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -no-pie)
run() { local name=$1; shift; "$cc" "${flags[@]}" "$@" -o "$work/$name"; "$work/$name"; }
run reconcile system/dinit/reconcile.c tools/dinit_reconcile_tests.c
run controller system/dinit/reconcile.c system/dinit/controller.c tools/dinit_controller_tests.c
run monitor system/dinit/reconcile.c system/dinit/controller.c system/dinit/monitor.c tools/dinit_monitor_tests.c
run stop system/dinit/stop.c tools/dinit_stop_tests.c
run dependency system/dinit/dependency.c system/dinit/boot_graph.c tools/dinit_dependency_tests.c
run fleet system/dinit/dependency.c system/dinit/boot_graph.c system/dinit/reconcile.c system/dinit/controller.c system/dinit/monitor.c system/dinit/fleet.c tools/dinit_fleet_tests.c
run session system/dinit/session.c tools/dinit_session_tests.c
run config system/dinit/config.c tools/dinit_config_tests.c
run init_config system/dinit/init_config.c tools/dinit_init_config_tests.c
run mount_policy system/dinit/init_config.c system/dinit/mount_policy.c tools/dinit_mount_policy_tests.c
run graph system/dinit/boot_graph.c tools/dinit_boot_graph_tests.c
run manifest system/dinit/boot_graph.c system/dinit/manifest.c tools/dinit_manifest_tests.c
run manifest_plan system/dinit/boot_graph.c system/dinit/manifest.c system/dinit/manifest_plan.c tools/dinit_manifest_plan_tests.c
run manifest_fuzz system/dinit/boot_graph.c system/dinit/manifest.c tools/dinit_manifest_fuzz_tests.c
run boot_supervisor system/dinit/dependency.c system/dinit/boot_graph.c system/dinit/boot_supervisor.c system/dinit/controller.c system/dinit/reconcile.c tools/dinit_boot_supervisor_tests.c
run runtime system/dinit/{runtime,dependency,boot_graph,boot_supervisor,controller,monitor,fleet,stop,reconcile,config,init_config,mount_policy,manifest,manifest_plan}.c tools/dinit_runtime_tests.c
for source in system/dinit/*.c; do
    echo "Freestanding compile: $source"
    "$cc" -std=c11 -Wall -Wextra -Werror -ffreestanding -fPIE -fno-stack-protector -mno-red-zone -c "$source" -o "$work/$(basename "$source").o"
done
echo 'Dinit prototype freestanding compilation: OK'
# The simulator executes the test-only PIE under Linux ptrace with mocked
# syscalls; it is not a substitute for a real DeiX/QEMU execution.
echo 'Building private ABI simulator'
"$cc" -std=c11 -Wall -Wextra -Werror -O2 tools/dinit_private_abi_sim.c -o "$work/simulator"
"$cc" -march=x86-64 -mtune=generic -nostdlib -nostartfiles -static-pie -fPIE -ffreestanding -fno-builtin \
    -DDEIX_DINIT_TEST_IMAGES=1 -fno-stack-protector -mno-red-zone -mgeneral-regs-only -Os -Wall -Wextra -Werror \
    -Wl,--build-id=none -Wl,-z,noseparate-code -o "$work/probe.elf" \
    tools/private_dinit_policy_test.c system/dinit/{runtime,dependency,boot_graph,boot_supervisor,controller,monitor,fleet,stop,reconcile,config,init_config,mount_policy,manifest,manifest_plan,private_abi}.c
objdump -d "$work/probe.elf" > "$work/probe.disasm"
if grep -Eq '%(xmm|ymm|zmm|mm[0-7])' "$work/probe.disasm"; then
    echo 'Dinit probe unexpectedly uses SIMD registers' >&2
    exit 1
fi
# VEX/EVEX prefixes also encode non-SIMD instructions such as BMI2 SHLX,
# which the default QEMU CPU (and older physical CPUs) need not support.
if grep -Eiq '^\s*[0-9a-f]+:\s+(c4|c5|62)\s' "$work/probe.disasm"; then
    echo 'Dinit probe unexpectedly uses VEX/EVEX instructions' >&2
    exit 1
fi
"$work/simulator" "$work/probe.elf"
"$work/simulator" "$work/probe.elf" --zombie
"$cc" -march=x86-64 -mtune=generic -nostdlib -nostartfiles -static-pie -fPIE -ffreestanding -fno-builtin \
    -fno-stack-protector -mno-red-zone -mgeneral-regs-only -Os -Wall -Wextra -Werror \
    -Wl,--build-id=none -Wl,-z,noseparate-code -o "$work/session.elf" \
    tools/private_session_probe.c system/dinit/session.c system/dinit/private_abi.c
objdump -d "$work/session.elf" > "$work/session.disasm"
if grep -Eq '%(xmm|ymm|zmm|mm[0-7])' "$work/session.disasm" ||
   grep -Eiq '^\s*[0-9a-f]+:\s+(c4|c5|62)\s' "$work/session.disasm"; then
    echo 'Dinit session probe unexpectedly uses SIMD or VEX/EVEX instructions' >&2
    exit 1
fi
"$work/simulator" "$work/session.elf" --session
