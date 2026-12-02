/* The stillness judge (still.h): the thresholds, and the continuity of the 0x06 observation. */
#include "still.h"

#include "lens_rx.h"

#define MS             1000u
#define STILL_QUIET_MS 300u
#define STILL_06       10u

/* More than STILL_GAP_MS without a 0x06 restarts the window: the proof of stillness must be
 * continuous. Six 0x06 periods (60 Hz, one per pair; 7_Docs/E-Mount/traces/195_samyang.txt), the
 * same threshold as the barrel button (BTN_GAP_US, mark.c). */
#define STILL_GAP_MS   100u

/* A 0x06 is dated by the call that first sees its rx06 count; callers run this on every 0x05 and
 * 0x06 they follow, so that is the frame's time. The gap is judged before that update: a window
 * restarts on the 0x06 that ends a gap, and is checked again on every call during one. */
bool still(still_t *w, uint64_t now)
{
    const lens_rx_t *l = lens_rx();
    bool gap = now - w->t06 > (uint64_t)STILL_GAP_MS * MS;
    if (!l->have06) return false;
    if (l->rx06 != w->n06) {
        w->n06 = l->rx06;
        w->t06 = now;
    }
    if (!w->have || gap || l->pos != w->pos || l->move != 0) {
        w->have = true;
        w->pos = l->pos;
        w->t = now;
        w->rx06 = l->rx06;
    } else if (now - w->t > (uint64_t)STILL_QUIET_MS * MS && l->rx06 - w->rx06 >= STILL_06) {
        return true;
    }
    return false;
}
