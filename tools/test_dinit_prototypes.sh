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
run config system/dinit/config.c tools/dinit_config_tests.c
run init_config system/dinit/init_config.c tools/dinit_init_config_tests.c
run graph system/dinit/boot_graph.c tools/dinit_boot_graph_tests.c
run manifest system/dinit/boot_graph.c system/dinit/manifest.c tools/dinit_manifest_tests.c
run manifest_fuzz system/dinit/boot_graph.c system/dinit/manifest.c tools/dinit_manifest_fuzz_tests.c
run boot_supervisor system/dinit/boot_graph.c system/dinit/boot_supervisor.c system/dinit/controller.c system/dinit/reconcile.c tools/dinit_boot_supervisor_tests.c
for source in system/dinit/*.c; do
    "$cc" -std=c11 -Wall -Wextra -Werror -ffreestanding -fPIE -fno-stack-protector -mno-red-zone -c "$source" -o "$work/$(basename "$source").o"
done
echo 'Dinit prototype freestanding compilation: OK'
