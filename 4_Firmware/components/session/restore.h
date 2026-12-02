/* Private interface of the return to the mark (restore.c), called by session.c on the session
 * task: the route is planned after startup, then its legs run as MOTION gotos that no host
 * command tracks. SESSION owns the lifecycle transitions and logs restore_cause on exit. */
#ifndef BSK_SESSION_RESTORE_H
#define BSK_SESSION_RESTORE_H

#include <stdbool.h>
#include <stdint.h>

#include "bsk_session.h"

/* What restore_track asks of the supervisor. */
typedef enum {
    RESTORE_WAIT,      /* The current leg is still moving; nothing to do. */
    RESTORE_NEXT,      /* Overshoot completed; final leg submitted. */
    RESTORE_END,       /* Restoration ended; SESSION enters READY and logs restore_cause. */
} restore_step_t;

/* Initialize retained storage, using internal fallback if NULL. Reuse only when warm and valid;
 * otherwise clear it. */
void restore_init(bsk_session_keep_t *keep, bool warm);

/* Discard recovery position so the next startup considers the stored mark. */
void restore_drop(void);

/* Called at the start of READY steps to retain recovery intent/position. */
void restore_note(void);

/* After mark loading completes or times out, choose a valid restoration route. True requires
 * restore_start; false requires READY and restore_skip. */
bool restore_plan(void);

/* Log a skipped plan after entering READY. nomark supplies the missing-mark reason; an
 * inadmissible chosen target is reported as limit. */
void restore_skip(const char *nomark);

/* After entering RESTORING, log the plan and submit its first leg at now microseconds. */
void restore_start(uint64_t now);

/* In RESTORING, at each advance at now microseconds. A changed key or measured range stops the
 * motion and ends restoration ("changed"); an arrived overshoot leg submits the final leg; an
 * arrival at the target ("arrived") or a stall ("stall") ends it. */
restore_step_t restore_track(uint64_t now);

/* Set the exit reason after q stops restoration. */
void restore_stop(void);

/* Exit reason for SESSION's journal record. */
const char *restore_cause(void);

#endif
