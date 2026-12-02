/* The return to the mark after startup (RESTORING), and the recovery position it prefers. The
 * recovery position survives powered link recovery and may survive a warm board reset through
 * caller-owned RTC storage. Explicit attach/detach/clear-fault and removal discard it. Missing
 * identity or measurement leaves the previous record untouched. */
#include "restore.h"

#include <string.h>

#include "bsk_journal.h"
#include "bsk_store.h"
#include "init.h"
#include "lens_rx.h"
#include "mark.h"
#include "motion.h"

/* The 135's approach overshoot, in steps: the distance its own preset recall overshoots by
 * (7_Docs/E-Mount/samyang.md § 3.2, astro mode). */
#define X_135          200

static struct {
    bsk_session_keep_t *keep;
    bool        have;
    bool        last;          /* The chosen target is the retained recovery position. */
    bsk_mark_t  m;
    /* Overshoot distance and first-leg destination; via equals target for a direct path. */
    int32_t     x, via;
    /* The current goto is the overshoot leg; s.m is not written during restoration
     * (restore_plan is only called in S_MARK). */
    bool        rs_via;
    /* Capture key and limits at planning time to detect changes before the next leg. */
    char        rs_key[BSK_STORE_KEY_MAX];
    int32_t     rs_fmin, rs_fmax;
    const char *rs_end;
} s;

static bsk_session_keep_t own;

/* FNV-1a over key, position and direction helps reject torn RTC updates after a reset. */
static uint32_t sum_of(const bsk_session_keep_t *k)
{
    uint32_t h = 2166136261u;
    uint8_t b[sizeof k->key + 3];
    memcpy(b, k->key, sizeof k->key);
    b[sizeof k->key] = (uint8_t)k->pos;
    b[sizeof k->key + 1] = (uint8_t)(k->pos >> 8);
    b[sizeof k->key + 2] = k->dir;
    for (size_t i = 0; i < sizeof b; i++) h = (h ^ b[i]) * 16777619u;
    return h;
}

/* Only warm initialization may reuse retained memory. Validate checksum and direction
 * independently: even checksum-matching garbage must not index outside the journal's direction
 * table.
 * last_get compares with mark.c's terminated 13-character key, so comparison stops within the
 * retained key storage even if that storage lacks a terminator. */
void restore_init(bsk_session_keep_t *keep, bool warm)
{
    s.keep = keep ? keep : &own;
    if (warm && s.keep->sum == sum_of(s.keep) && s.keep->dir <= BSK_APPROACH_DECREASING) return;
    restore_drop();
}

void restore_drop(void) { memset(s.keep, 0, sizeof *s.keep); }

/* Retain the active command's intended arrival direction; without a differing target, use the
 * last measured movement direction. This preserves intent across link recovery rather than a
 * transient intermediate position. */
void restore_note(void)
{
    const lens_rx_t *l = lens_rx();
    const char *k = mark_key();
    bsk_session_keep_t n;
    uint16_t to, from;
    if (!k[0] || !l->have06) return;
    memset(&n, 0, sizeof n);
    memcpy(n.key, k, strlen(k));
    n.pos = l->pos;
    n.dir = mark_dir();
    if (motion_aim(&to, &from)) {
        n.pos = to;
        if (to != from) n.dir = to > from ? BSK_APPROACH_INCREASING : BSK_APPROACH_DECREASING;
    }
    n.sum = sum_of(&n);
    *s.keep = n;
}

static bool last_get(bsk_mark_t *m)
{
    const char *k = mark_key();
    if (!k[0] || strcmp(k, s.keep->key)) return false;
    m->position = s.keep->pos;
    m->approach_dir = s.keep->dir;
    return true;
}

/* Preserve approach direction to take up backlash, even when already at the target if the last
 * observed direction differs. Unknown direction defaults to decreasing. Clamp the overshoot to
 * measured limits; it may collapse into a single direct leg. An inadmissible recovery target
 * does not fall back to the stored mark. */
bool restore_plan(void)
{
    const lens_rx_t *l = lens_rx();
    bsk_mark_t m;
    int32_t x, via;
    bool inc, taken;
    s.last = last_get(&m);
    s.have = s.last || mark_get(&m);
    if (!s.have) return false;
    s.m = m;
    if (!motion_admit(m.position)) return false;
    x = init_lens() == BSK_BENCH_SAMYANG135 ? X_135 : (l->fmax - l->fmin) / 100;
    if (x < 1) x = 1;
    inc = m.approach_dir == BSK_APPROACH_INCREASING;
    taken = l->pos == m.position && mark_dir() == (inc ? BSK_APPROACH_INCREASING : BSK_APPROACH_DECREASING);
    via = m.position;
    if (inc && l->pos >= m.position && !taken) via = m.position - x < l->fmin ? l->fmin : m.position - x;
    if (!inc && l->pos <= m.position && !taken) via = m.position + x > l->fmax ? l->fmax : m.position + x;
    s.x = x;
    s.via = via;
    memcpy(s.rs_key, mark_key(), sizeof s.rs_key);
    s.rs_fmin = l->fmin;
    s.rs_fmax = l->fmax;
    return true;
}

void restore_skip(const char *nomark)
{
    if (!s.have) bsk_journal_restore_skip(nomark, false, NULL);
    else bsk_journal_restore_skip("limit", s.last, &s.m);
}

void restore_start(uint64_t now)
{
    bsk_journal_restore(&s.m, s.last, s.x, s.via == s.m.position ? -1 : s.via);
    s.rs_via = s.via != s.m.position;
    motion_restore((uint16_t)s.via, now);
}

/* Compare newly known key/limits with the planning snapshot. Temporary absence is handled by
 * stream-loss policy, not as a changed destination. A received invalid range is [0,0] with
 * have06 set and does count as changed. */
static bool changed(void)
{
    const lens_rx_t *l = lens_rx();
    const char *k = mark_key();
    return (k[0] && strcmp(k, s.rs_key)) || (l->have06 && (l->fmin != s.rs_fmin || l->fmax != s.rs_fmax));
}

/* Check changed identity/limits before launching the next leg; stop rather than replan a route
 * for a different lens or focal length. */
restore_step_t restore_track(uint64_t now)
{
    bsk_motion_state_t m = motion_state();
    if (changed()) {
        (void)motion_stop(now);
        s.rs_end = "changed";
        return RESTORE_END;
    }
    if (m == MOTION_ARRIVED && s.rs_via) {
        s.rs_via = false;
        motion_restore((uint16_t)s.m.position, now);
        return RESTORE_NEXT;
    }
    if (m == MOTION_ARRIVED) s.rs_end = "arrived";
    else if (m == MOTION_STALLED) s.rs_end = "stall";
    else return RESTORE_WAIT;
    return RESTORE_END;
}

void restore_stop(void) { s.rs_end = "stop"; }

const char *restore_cause(void) { return s.rs_end; }
