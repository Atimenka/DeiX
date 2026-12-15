#ifndef DEIX_DINIT_STOP_H
#define DEIX_DINIT_STOP_H
#include "monitor.h"
/* Experimental explicit stop of one already-tracked running service. The
 * caller must give this object exclusive ownership of the controller (do not
 * run the fleet/monitor on it concurrently). It cannot cancel an in-flight
 * start, adopt unknown processes, or order a fleet shutdown. */
struct dinit_stop {
    struct dinit_controller *controller;
    uint64_t token;
    uint32_t pid;
    int done, uncertain, checking_exit;
};
enum dinit_stop_result { DINIT_STOP_ERROR=-1, DINIT_STOP_IDLE=0,
    DINIT_STOP_PROGRESS=1, DINIT_STOP_DONE=2, DINIT_STOP_UNCERTAIN=3 };
/* A successful stop is final: the controller is left EXITED, not scheduled for
 * restart. Lost results or absent process status are latched as uncertain;
 * external recovery is required and no subsequent stop is submitted. */
enum dinit_stop_result dinit_stop_step(struct dinit_stop *, const struct dinit_kernel *,
    const struct dinit_monitor_io *);
#endif
