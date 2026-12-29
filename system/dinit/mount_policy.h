#ifndef DEIX_DINIT_MOUNT_POLICY_H
#define DEIX_DINIT_MOUNT_POLICY_H
#include "init_config.h"
/* Port of the current Vault mount decision for parsed init commands. This is
 * only a policy decision: it neither mounts nor authenticates a device. Core
 * must independently enforce security invariants when a mount ABI exists. */
enum dinit_mount_result { DINIT_MOUNT_ALLOWED, DINIT_MOUNT_USERDATA_MODE,
    DINIT_MOUNT_USERDATA_FS, DINIT_MOUNT_SYSTEM_POLICY, DINIT_MOUNT_INVALID };
enum dinit_mount_result dinit_mount_check(const unsigned char *input, size_t len,
                                          const struct dinit_init_command *command);
#endif
