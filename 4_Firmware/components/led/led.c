/* The status LED: from successive session snapshots, the LED level to show. Pure C, without PWM or clock of
 * its own; led_board.c drives the pin from it. Each pattern's timing and levels are the tables below. */
#include "bsk_led.h"

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

#define MS     1000u
/* A level: pct percent of the ceiling, on the BSK_LED_FULL scale; signed, it feeds seg_t and level(). */
#define L(pct) ((pct) * (int32_t)(BSK_LED_FULL / 100u))


/* Segments use milliseconds and linear interpolation; equal endpoints produce a steady level. */
typedef struct { uint16_t ms; int16_t from, to; } seg_t;
typedef struct { const seg_t *seg; size_t n; } pattern_t;
#define PATTERN(a) {a, sizeof a / sizeof a[0]}

#define ON_MS      1000
#define HOLD_MS    300           /* Keep activity visible after the last observed focus step. */
#define BREATH_LO  L(10)
#define BREATH_HI  L(50)
#define BREATH_MS  6000
#define LIFE_HI    L(50)
#define LIFE_MS    2000
#define LIFE_EVERY 10000
#define FAULT_ON   300
#define FAULT_OFF  300
#define FAULT_REST 2000
#define FAULT_LOST 1
#define FAULT_HOME 3
/* The no-link warning, from the start of the steady ON: NOLINK_BURSTS bursts of NOLINK_FLASHES flashes from NOLINK_AT.
 * NOLINK_REST follows the last flash of each burst, the last burst's included: that pause separates the warning from
 * the pattern after it. Its groups of four flashes make it readable: the patterns that group flashes between pauses
 * (mark saved, RECOVERING, FAULT) have at most three in a group, and IN, OUT, the init and RESTORING repeat one flash
 * at a constant period. */
#define NOLINK_AT      2000
#define NOLINK_ON      80
#define NOLINK_OFF     80
#define NOLINK_FLASHES 4
#define NOLINK_REST    1500
#define NOLINK_BURST   (NOLINK_FLASHES * (NOLINK_ON + NOLINK_OFF) - NOLINK_OFF + NOLINK_REST)
#define NOLINK_BURSTS  3
#define NOLINK_END     (NOLINK_AT + NOLINK_BURSTS * NOLINK_BURST)

static const seg_t S_SEEN[] = {{400, L(100), L(100)}};
static const seg_t S_INIT_OK[] = {{500, 0, L(100)}};
static const seg_t S_ARRIVED[] = {{1000, L(100), L(100)}};
static const seg_t S_APERTURE[] = {{80, L(100), L(100)}};
static const seg_t S_MARK_SET[] = {{100, L(100), L(100)}, {150, 0, 0},
                                   {100, L(100), L(100)}, {150, 0, 0},
                                   {100, L(100), L(100)}, {150, 0, 0}};
static const seg_t S_MARK_CLEAR[] = {{500, L(100), 0}};
/* IN means increasing position; OUT means decreasing position, independent of lens model. */
static const seg_t S_IN[] = {{60, L(100), L(100)}, {140, 0, 0}};
static const seg_t S_OUT[] = {{350, L(100), L(100)}, {350, 0, 0}};
static const seg_t S_INIT[] = {{100, L(30), L(30)}, {900, 0, 0}};
static const seg_t S_RESTORE[] = {{40, L(100), L(100)}, {60, 0, 0}};
static const seg_t S_RECOVER[] = {{100, L(100), L(100)}, {100, 0, 0},
                                  {100, L(100), L(100)}, {1700, 0, 0}};
static const seg_t S_BREATH[] = {{BREATH_MS / 2, BREATH_LO, BREATH_HI}, {BREATH_MS / 2, BREATH_HI, BREATH_LO}};
static const seg_t S_LIFE[] = {{LIFE_EVERY - LIFE_MS, 0, 0}, {LIFE_MS / 2, 0, LIFE_HI}, {LIFE_MS / 2, LIFE_HI, 0}};

static const pattern_t M_SEEN = PATTERN(S_SEEN), M_INIT_OK = PATTERN(S_INIT_OK), M_ARRIVED = PATTERN(S_ARRIVED),
                       M_APERTURE = PATTERN(S_APERTURE), M_MARK_SET = PATTERN(S_MARK_SET), M_MARK_CLEAR = PATTERN(S_MARK_CLEAR),
                       M_IN = PATTERN(S_IN), M_OUT = PATTERN(S_OUT), M_INIT = PATTERN(S_INIT), M_RESTORE = PATTERN(S_RESTORE),
                       M_RECOVER = PATTERN(S_RECOVER), M_BREATH = PATTERN(S_BREATH), M_LIFE = PATTERN(S_LIFE);


/* POWERING, IDENTIFYING and HOMING share a phase origin so initialization does not restart the
 * LED pattern at each state change. */
typedef enum { F_OFF, F_INIT, F_RESTORE, F_READY, F_RECOVER, F_FAULT } fam_t;

/* The previous snapshot reduced to what observe() reads; field names are those of bsk_status_t. */
typedef struct {
    int32_t  focus_position;
    uint16_t aperture_current, mark_sets, mark_clears;
    uint8_t  session_state;
    bool     measured;
} past_t;

static struct {
    uint8_t        ceiling;        /* Percent. */
    uint64_t       t_boot;         /* Start of the steady ON pattern. */
    bool           seen;           /* A previous snapshot exists. */
    past_t         prev;
    uint64_t       t_fam;          /* Entry into family(prev.session_state). */
    const pattern_t *punct;        /* One-shot pattern running since t_punct; NULL when none. */
    uint64_t       t_punct;
    /* Last measured direction: +1 increasing, -1 decreasing, 0 not yet observed. */
    int8_t         dir;
    uint64_t       t_act, t_step;  /* Activity pattern origin and most recent measured step. */
    bsk_led_link_t link;
    bool           nolink_over;    /* The warning ended or was ruled out: the link is never read again. */
} d = {.ceiling = 100};

static fam_t family(uint8_t s)
{
    switch (s) {
    case SESSION_POWERING:
    case SESSION_IDENTIFYING:
    case SESSION_HOMING: return F_INIT;
    case SESSION_RESTORING: return F_RESTORE;
    case SESSION_READY: return F_READY;
    case SESSION_RECOVERING: return F_RECOVER;
    case SESSION_FAULT: return F_FAULT;
    default: return F_OFF;
    }
}

/* For a one-shot pattern, set *over at its end; callers initialize it to false. Looping patterns
 * retain their phase modulo total duration. */
static int32_t level(const pattern_t *m, uint64_t e, bool loop, bool *over)
{
    uint64_t total = 0;
    for (size_t i = 0; i < m->n; i++) total += m->seg[i].ms;
    if (loop) {
        e %= total;
    } else if (e >= total) {
        *over = true;
        return 0;
    }
    for (size_t i = 0; i < m->n; i++) {
        const seg_t *s = &m->seg[i];
        if (e < s->ms) return s->from + (int32_t)(s->to - s->from) * (int32_t)e / s->ms;
        e -= s->ms;
    }
    return 0;
}

static int32_t fault(bsk_err_t why, uint64_t e)
{
    uint32_t n = why == E_LOST ? FAULT_LOST : FAULT_HOME;
    e %= n * (FAULT_ON + FAULT_OFF) + FAULT_REST;
    return e < n * (FAULT_ON + FAULT_OFF) && e % (FAULT_ON + FAULT_OFF) < FAULT_ON ? L(100) : 0;
}

/* The warning's level, e ms after its start. */
static int32_t nolink(uint64_t e)
{
    e %= NOLINK_BURST;
    return e < NOLINK_FLASHES * (NOLINK_ON + NOLINK_OFF) && e % (NOLINK_ON + NOLINK_OFF) < NOLINK_ON ? L(100) : 0;
}

/* Whether the warning plays at e ms from the start of the steady ON. The link is read only from NOLINK_AT to NOLINK_END,
 * and only until it is first seen: a link lost later has no pattern, and replugging the USB-C cable power-cycles the
 * board, which starts this over. */
static bool nolink_playing(uint64_t e)
{
    if (d.nolink_over || e < NOLINK_AT) return false;
    d.nolink_over = e >= NOLINK_END || d.link();
    return !d.nolink_over;
}

static bool active(uint64_t now) { return d.dir != 0 && now - d.t_step < (uint64_t)HOLD_MS * MS; }

static void punct(const pattern_t *m, uint64_t now)
{
    d.punct = m;
    d.t_punct = now;
}

static bool measured(const bsk_status_t *s) { return (s->capabilities & CAP_LIMITS_REPORTED) != 0; }

/* Compare consecutive measured positions (CAP_LIMITS_REPORTED, set exactly when a 0x06 was read)
 * so validity transitions do not look like movement; a step is IN when the position increases, OUT
 * when it decreases, for every lens and in every state. Aperture codes are read only when nonzero,
 * and their change only in READY. Mark action counters, in READY, distinguish gestures from a zoom
 * or a reload, which change mark_valid and mark_position without a gesture. Leaving RESTORING with
 * MOTION_ARRIVED on the first READY snapshot shows "arrived", any other entry into READY "init OK".
 * OFF -> POWERING is the only sign that a lens was seen (presence is not published); removal has
 * no pattern. FAULT patterns come from last_error, which is published only in FAULT, so a
 * bench_core refusal has no pattern. The last punct wins, so call order sets priority. */
static void observe(const past_t *p, const bsk_status_t *c, uint64_t now)
{
    fam_t f = family(c->session_state);
    if (f != family(p->session_state)) d.t_fam = now;
    if (f == F_FAULT) {
        d.punct = NULL;
        return;
    }
    if (p->session_state == SESSION_OFF && c->session_state == SESSION_POWERING) punct(&M_SEEN, now);
    if (p->session_state != SESSION_READY && c->session_state == SESSION_READY)
        punct(p->session_state == SESSION_RESTORING && c->motion_state == MOTION_ARRIVED ? &M_ARRIVED : &M_INIT_OK, now);
    if (p->measured && measured(c) && c->focus_position != p->focus_position) {
        int8_t dir = c->focus_position > p->focus_position ? 1 : -1;
        if (!active(now) || dir != d.dir) d.t_act = now;
        d.dir = dir;
        d.t_step = now;
    }
    if (p->session_state == SESSION_READY && c->session_state == SESSION_READY) {
        if (p->aperture_current && c->aperture_current && c->aperture_current != p->aperture_current) punct(&M_APERTURE, now);
        if (c->mark_clears != p->mark_clears) punct(&M_MARK_CLEAR, now);
        if (c->mark_sets != p->mark_sets) punct(&M_MARK_SET, now);
    }
}

/* One-shots restart their own phase without shifting the background phase. The no-link warning
 * masks everything else without touching its state, and observe() keeps running under it, so each
 * pattern comes back at the phase it would have had. Apply brightness scaling only to the final
 * level. */
static int32_t intensity(const bsk_status_t *st, uint64_t now)
{
    fam_t f = family(st->session_state);
    bool over = false;
    int32_t v;
    if (now - d.t_boot < (uint64_t)ON_MS * MS) return L(100);
    if (nolink_playing((now - d.t_boot) / MS)) return nolink((now - d.t_boot) / MS - NOLINK_AT);
    if (f == F_FAULT) return fault(st->last_error, (now - d.t_fam) / MS);
    if (d.punct) {
        v = level(d.punct, (now - d.t_punct) / MS, false, &over);
        if (!over) return v;
        d.punct = NULL;
    }
    if (active(now)) return level(d.dir > 0 ? &M_IN : &M_OUT, (now - d.t_act) / MS, true, &over);
    switch (f) {
    case F_INIT: return level(&M_INIT, (now - d.t_fam) / MS, true, &over);
    case F_RESTORE: return level(&M_RESTORE, (now - d.t_fam) / MS, true, &over);
    case F_RECOVER: return level(&M_RECOVER, (now - d.t_fam) / MS, true, &over);
    case F_READY: return level(&M_BREATH, (now - d.t_fam) / MS, true, &over);
    default: return level(&M_LIFE, (now - d.t_fam) / MS, true, &over);
    }
}

void bsk_led_init(uint64_t now_us, bsk_led_link_t link)
{
    memset(&d, 0, sizeof d);
    d.ceiling = 100;
    d.t_boot = now_us;
    d.link = link;
}

uint16_t bsk_led_eval(const bsk_status_t *st, uint64_t now_us)
{
    if (d.seen) {
        observe(&d.prev, st, now_us);
    } else {
        d.t_fam = now_us;
        d.seen = true;
    }
    d.prev = (past_t){.focus_position = st->focus_position, .aperture_current = st->aperture_current,
                      .mark_sets = st->mark_sets, .mark_clears = st->mark_clears, .session_state = st->session_state,
                      .measured = measured(st)};
    return (uint16_t)((uint32_t)intensity(st, now_us) * d.ceiling / 100u);
}

bool bsk_led_ceiling_set(unsigned pct)
{
    if (pct > 100) return false;
    d.ceiling = (uint8_t)pct;
    return true;
}

uint8_t bsk_led_ceiling(void) { return d.ceiling; }
