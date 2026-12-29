#ifndef DEIX_DINIT_MANIFEST_PLAN_H
#define DEIX_DINIT_MANIFEST_PLAN_H
#include "manifest.h"
#include "controller.h"
/* Build a graph and controllers from a parsed manifest. Supports only private
 * static ELF paths (elf: or cmd: under /system/services/), with uid 0 and no
 * delegated caps. proc: and legacy MEX are explicitly unsupported. Results
 * are committed together on success; all prior output remains untouched on
 * error. Slices reference immutable input bytes for the plan's lifetime.
 * Test-only builds may additionally use /system/tests/. */
int dinit_manifest_plan(const unsigned char *, size_t, const struct dinit_manifest *,
                        struct dinit_boot_graph *, struct dinit_controller *, size_t capacity);
#endif
