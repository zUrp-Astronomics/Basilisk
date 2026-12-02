/* The test decoder of the journal's `* rx` and `* tx` lines, which rebuilds the frames as PROTOCOL.md (LOG ALL)
 * describes them. Compiled into test_journal, test_session135 and test_std (sim/test/programs.sh); never for the board.
 *
 * The journal read line by line, in the order the board wrote it, as a human or the page would read it: each whole
 * frame (one line, or its pieces `+<off>/<len>#<id>` reassembled) is the reference for its direction and its type;
 * each `~<tt>` line is rebuilt from it; `* lost <n>` forgets every reference. The decoder interprets neither the
 * 0x0A nor `LOG ALL`: the board itself rewrites the next frame whole (PROTOCOL.md). */
#ifndef JDECODE_H
#define JDECODE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "bsk_phy.h"

typedef struct {
    bool        rx;      /* `* rx`, otherwise `* tx` */
    uint64_t    ms;      /* the line's timestamp */
    bool        known;   /* false: a difference without a reference (after `* lost`); only f.msg[0] is known */
    bool        diff;    /* the frame comes from a `~<tt>` line */
    bsk_frame_t f;
} jd_frame_t;

typedef enum { JD_NONE, JD_FRAME, JD_BAD } jd_rc_t;

/* The line `line` (without line ending): JD_FRAME, a frame in `out`; JD_NONE, nothing (another line, a piece that does
 * not complete its frame); JD_BAD, a malformed `* rx|tx` line (`why` says why). */
jd_rc_t jd_line(const char *line, jd_frame_t *out, const char **why);

/* Forgets everything: references and pieces in progress. */
void jd_reset(void);

/* The journal drained as the board's journal task drains it (everything the ring holds, then a 20 ms wait), measured
 * and decoded: what would go out on USB (each line and its line ending), per second since t0 and per drain; the most
 * the ring held at a drain (each line and its 3 header bytes in the ring). A line of a stale generation (from before
 * LOG OFF) is neither written nor decoded, as on the board. */
#define JD_DRAINS 4096u
typedef struct {
    uint64_t t0_us;
    uint64_t bytes, lines;
    uint32_t sec[128];             /* bytes of second k since t0 */
    uint32_t per[JD_DRAINS];       /* bytes of each drain */
    size_t   n_drains;
    size_t   ring_max;
    unsigned lost, rxflood, bad, unknown, frames;
} jd_meter_t;

/* One drain at time `now_us`: each line decoded; each frame given to `cb`. A `* lost` or `* rxflood` line is counted,
 * an unreadable line too (bad, printed). */
void jd_drain(jd_meter_t *m, uint64_t now_us, void (*cb)(const jd_frame_t *d, void *ctx), void *ctx);

/* The worst of the first `secs` seconds since t0; the worst total of `k` consecutive drains. */
uint32_t jd_worst_second(const jd_meter_t *m, size_t secs);
uint32_t jd_worst_window(const jd_meter_t *m, size_t k);

#endif
