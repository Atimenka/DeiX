#ifndef DEIX_DINIT_PRIVATE_ABI_H
#define DEIX_DINIT_PRIVATE_ABI_H
#include "controller.h"
#include "config.h"
#include "monitor.h"
#include "session.h"
/* Only call from a private DeiX ELF. Does not acquire capabilities. */
void dinit_private_kernel(struct dinit_kernel *out);
void dinit_private_config_io(struct dinit_config_io *out);
void dinit_private_manifest_io(struct dinit_config_io *out);
void dinit_private_monitor_io(struct dinit_monitor_io *out);
/* Reading requires non-delegable READ_SESSION; this does not grant it. */
void dinit_private_session_io(struct dinit_session_io *out);
int64_t dinit_private_time_ms(void);
int dinit_private_heartbeat(void);
#endif
