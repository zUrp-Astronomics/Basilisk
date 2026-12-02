/* The SESSION supervisor: the lens lifecycle (OFF, POWERING, IDENTIFYING, HOMING, READY, RESTORING,
 * RECOVERING, FAULT), the private steps that sequence each state, and the order in which the
 * submodules (init, motion, ring, mark, cmd, restore) run on each event and deadline. The published
 * state is separate from the private step; bsk_session.h defines the caller's clock and command
 * contracts. */
#include "bsk_session.h"

#include <string.h>

#include "bsk_journal.h"
#include "bsk_phy.h"
#include "bsk_txn.h"
#include "cmd.h"
#include "drive.h"
#include "init.h"
#include "lens_rx.h"
#include "motion.h"
#include "mark.h"
#include "restore.h"
#include "ring.h"
#include "still.h"

#define MS 1000u

#define RAIL_MS        50u
#define HS_LOW_MS      15u    /* Lens state-1 reset timing used by the startup sequence. */
#define HS_HOLD_MS     3u
#define AF_STOP_MS     100u
#define MAX_FAILS      4
#define VD_HZ          60u
#define ACK_CAP        8u
/* Two aperture fields in 0x03 data offsets 3-4 and 5-6, excluding type. */
#define AP_OFF         3u
#define AP_F18         0x11B2u /* Initial aperture target, f/1.8; clamped after range decoding. */
#define STEP_EVENTS    64u
/* Selected mark-read wait budget, not a measured NVS latency bound. */
#define MARK_WAIT_MS   500u

static const uint8_t HOME10[] = {0x10, 0x08};   /* Bit 3 requests focus-only homing. */

/* TRANSACTION's builders do not check their bounds (bsk_txn.h): the aperture target, offsets
 * AP_OFF to AP_OFF + 3, lies within 0x03; the homing 0x10 fits in a message. */
_Static_assert(AP_OFF + 3 < BSK_TXN_LOOP03_LEN - 1, "the aperture setpoint is in the 0x03");
_Static_assert(sizeof HOME10 <= BSK_MSG_MAX, "the homing 0x10 fits in a message");

/* Handshake: BODY_CS low 15 ms, high, wait for LENS_CS high, 3 ms, BODY_CS low, wait for LENS_CS
 * low, then 0x01. It observes LENS_CS levels, read at POWERING then tracked by edges, not only
 * new edges: a powered Sony can already hold it high. Either wait times out into 0x01
 * initialization, whose result decides whether communication works. */
typedef enum {
    S_NONE,
    S_RAIL_LOGIC,
    S_RAIL_MOTOR,
    S_HS_LOW,
    S_HS_UP,        /* BODY_CS high; wait for LENS_CS high. */
    S_HS_HOLD,      /* Hold after observing LENS_CS high. */
    S_HS_DOWN,      /* BODY_CS low; wait for LENS_CS low. */
    S_INIT,
    S_FIRST05,      /* Loop started; wait for a usable first 0x05. */
    S_PROBE05,
    S_HOME_PAUSE,   /* Pause after requesting stop before startup homing. */
    S_HOME10,
    S_STILL,
    S_MARK,
    S_WATCH,        /* Stream monitoring: READY/RESTORING stream loss, FAULT staleness only. */
    S_REC_WAIT,
} step_t;

static struct {
    bsk_session_params_t p;
    bsk_session_state_t  state;
    step_t               step;
    uint64_t             now;         /* Historical event/deadline time advanced by run(). */
    /* Real-time sample for the current step or inter-step command, supplied by bsk_session_real. */
    uint64_t             real;
    uint64_t             due;         /* Current step deadline, or UINT64_MAX. */
    bool                 vd_on;
    bool                 lens_cs;     /* Initial physical level, then updated by LENS_CS events. */
    /* acted() timestamp of BODY_CS rise, for handshake diagnostics. */
    uint64_t             hs_body_up;
    /* Observed LENS_CS rise latency after BODY_CS, in microseconds; zero when already high. */
    uint64_t             hs_up_us;
    int                  fails;
    bsk_err_t            last_error;

    uint16_t             ap;
    /* Last accepted 0x05/0x06 timestamps, initially S_WATCH entry time. */
    uint64_t             t05, t06;

    still_t  home_still;

    bool     present;
    bool     held;                    /* Explicit OFF hold from DETACH, cleared by ATTACH. */

    bsk_ack_t acks[ACK_CAP];
    unsigned  ack_head, ack_n;

    /* Board-lifetime diagnostics for PHY timestamps arriving out of order. */
    uint64_t  ev_t;
    uint32_t  ev_back, ev_back_us;
} s;

/* Log the state transition before its restoration detail, so a limited journal retains the
 * context first. */
static void enter(bsk_session_state_t st)
{
    bool left = s.state == SESSION_RESTORING && st != SESSION_RESTORING;
    s.state = st;
    bsk_journal_session((uint8_t)st, s.last_error);
    if (left) bsk_journal_restore_end(st == SESSION_READY ? restore_cause() : bsk_state_name((uint8_t)st));
}

/* Write both aperture fields: the documented F051 chooses between them using another mode bit. */
void session_aperture_hold(uint16_t code)
{
    s.ap = code;
    for (uint8_t i = 0; i < 4; i++) bsk_txn_loop03((uint8_t)(AP_OFF + i), 0xFF, (uint8_t)(i & 1 ? code >> 8 : code));
}

uint16_t session_aperture_target(void) { return s.ap; }

/* Forget lens-session state in dependency order: stop transactions before resolving held
 * operations, clear decoded identity before recomputing recognition. Keep board-lifetime state,
 * pending store writes, recovery position and CUSTOM desynchronization according to their
 * owners' contracts. */
static void forget(void)
{
    bsk_txn_loop(false);
    lens_rx_forget();
    motion_forget();
    ring_forget();
    mark_forget();
    session_aperture_hold(AP_F18);
    init_forget();
    cmd_forget();
}


/* MOTION and command admission queue their acknowledgements here (motion.h). */
void session_ack(uint32_t seq, bsk_ack_result_t r, bsk_err_t why)
{
    if (s.ack_n == ACK_CAP) {
        s.ack_head = (s.ack_head + 1) % ACK_CAP;
        s.ack_n--;
    }
    s.acks[(s.ack_head + s.ack_n) % ACK_CAP] = (bsk_ack_t){.seq = seq, .result = r, .reason = why};
    s.ack_n++;
}

/* board_goto reads its synchronous admission acknowledgement without draining the host queue. */
const bsk_ack_t *session_ack_last(void) { return &s.acks[(s.ack_head + s.ack_n - 1) % ACK_CAP]; }


/* Response waits follow event time, so late consumption does not turn an on-time reply into a
 * timeout. Use settle for delays following board actions. */
static void wait_for(step_t st, uint32_t ms)
{
    s.step = st;
    s.due = s.now + (uint64_t)ms * MS;
}

/* Later of event/deadline time and the caller's real-time sample; not a fresh clock read. */
static uint64_t acted(void) { return s.now > s.real ? s.now : s.real; }

/* Do not base rail/handshake delays on an expired historical deadline: catch-up could otherwise
 * toggle successive outputs without the intended wait. */
static void settle(step_t st, uint32_t ms)
{
    s.step = st;
    s.due = acted() + (uint64_t)ms * MS;
}

/* Release signal lines before cutting rails to avoid back-powering the lens. BODY_CS returns low
 * even if handshake is interrupted; drive lines again only after both rails have settled. */
static void lines_rest(void)
{
    bsk_phy_lines(false);
    bsk_phy_vd(0);
    s.vd_on = false;
}

static void to_off(void)
{
    motion_leave(E_ABORTED);
    restore_drop();
    enter(SESSION_OFF);
    s.step = S_NONE;
    s.due = UINT64_MAX;
    forget();
    lines_rest();
    bsk_phy_rail(BSK_RAIL_MOTOR, false);
    bsk_phy_rail(BSK_RAIL_LOGIC, false);
    cmd_rails_cut();
    s.fails = 0;
    s.last_error = E_OK;
}

/* A removal may make PHY reject activation. Its retained presence event will drive SESSION to
 * OFF; these calls do not infer removal from individual return values. */
static void to_powering(void)
{
    enter(SESSION_POWERING);
    s.last_error = E_OK;
    forget();
    s.lens_cs = bsk_phy_lens_cs();
    bsk_phy_rail(BSK_RAIL_LOGIC, true);
    settle(S_RAIL_LOGIC, RAIL_MS);
}

static void to_identifying(void)
{
    enter(SESSION_IDENTIFYING);
    s.step = S_INIT;
    s.due = UINT64_MAX;
    init_start(s.now);
}

static void to_homing(void)
{
    enter(SESSION_HOMING);
    (void)drive_stop();
    settle(S_HOME_PAUSE, AF_STOP_MS);
}

/* Use +1 microsecond because loss requires strictly more than lost_ms without a report. */
static uint64_t lost_us(void) { return (uint64_t)s.p.lost_ms * MS + 1; }

/* Schedule the earlier stream expiry first; after invalidating that stream, wait for the other.
 * Both expired is link loss in READY or RESTORING. FAULT has no link loss: both expired only
 * invalidate their data (fault_silent). */
static void watch_due(void)
{
    uint64_t d05 = s.t05 + lost_us(), d06 = s.t06 + lost_us();
    uint64_t lo = d05 < d06 ? d05 : d06, hi = d05 < d06 ? d06 : d05;
    s.due = lo > s.now ? lo : hi;
}

/* Stream monitoring, armed in READY, RESTORING and FAULT. Each stream's deadline is rearmed by
 * every 0x05 or 0x06 read (on_frame), and starts from this entry time: startup telemetry always
 * precedes entry (by up to MARK_WAIT_MS and still.c's gap), so counting from it could expire
 * before lost_ms in the state, or in the past. Expiring one stream invalidates its data
 * (lens_rx_stale); link loss requires lost_ms in READY or RESTORING without 0x05 or 0x06. FAULT
 * has no link loss: both streams stopped only invalidate their data (fault_silent). */
static void watch(void)
{
    s.step = S_WATCH;
    s.t05 = s.t06 = s.now;
    watch_due();
}

static void to_ready(void)
{
    enter(SESSION_READY);
    s.fails = 0;
    watch();
}

/* FAULT has no automatic retry deadline and leaves loop/VD configuration unchanged. Removal or
 * explicit host lifecycle commands can leave it. Its only deadlines are the streams': what a
 * stopped stream carried is not published as true while the lens is silent. */
static void to_fault(bsk_err_t why)
{
    s.last_error = why;
    enter(SESSION_FAULT);
    watch();
}

/* Both streams expired in FAULT. Expiring at the same instant, neither has been invalidated by the
 * other's deadline, so both are invalidated here. No state, rail, line or lens traffic follows,
 * and no failure is counted: an automatic restart would loop forever on a lens whose homing fails.
 * The next frame rearms the deadline of its stream (on_frame). */
static void fault_silent(void)
{
    lens_rx_stale(0x06);
    lens_rx_stale(0x05);
    mark_frame(0x05);
    s.due = UINT64_MAX;
}

static void to_recovering(void)
{
    enter(SESSION_RECOVERING);
    wait_for(S_REC_WAIT, s.p.retry_wait_ms);
}

static void fail_counted(void)
{
    if (++s.fails >= MAX_FAILS) to_fault(E_LOST);
    else to_recovering();
}

static void boot_end(void) { wait_for(S_MARK, MARK_WAIT_MS); }

/* A mark-read timeout still considers any available mark/recovery target; it only supplies the
 * skip reason if no target exists. Enter the state before logging the plan or skip detail. */
static void boot_decide(const char *nomark)
{
    if (!restore_plan()) {
        to_ready();
        restore_skip(nomark);
        return;
    }
    enter(SESSION_RESTORING);
    watch();
    restore_start(s.now);
}

static void served(void)
{
    /* Successful initialization already homed; do not repeat it. */
    if (init_done()) boot_end();
    else to_homing();
}

/* This probe follows a successful initial 0x01, so a completely silent lens cannot reach it. */
static void probe(void)
{
    /* An existing valid 0x05 satisfies the probe immediately; only probe timeout counts as
     * failure. */
    wait_for(S_PROBE05, s.p.probe05_ms);
}

static void on_init(init_next_t n)
{
    switch (n) {
    case INIT_END:
        wait_for(S_FIRST05, s.p.first05_ms);
        break;
    case INIT_FAIL:
        fail_counted();
        break;
    case INIT_HOME_FAILED:
        to_fault(E_HOME_FAILED);
        break;
    default:
        break;
    }
}

static void still_check(void)
{
    if (still(&s.home_still, s.now)) boot_end();
}


/* Called only for S_INIT or S_HOME10, as selected by asking(). */
static void on_reply(bool ok, const bsk_frame_t *r, bsk_err_t why)
{
    if (s.step == S_INIT) {
        /* TRANSACTION ended the request on a frame of its type, so this is the init's own 0x08.
         * r is its last reply when !ok, possibly another session's. */
        if (ok && r->msg[0] == 0x08) {
            lens_rx_08(r);
            session_aperture(s.ap);
        }
        on_init(init_reply(ok, r, why, s.now));
    } else if (ok && !lens_rx_full(r)) {
        fail_counted();
    } else if (ok && lens_rx_home_failed(r)) {
        to_fault(E_HOME_FAILED);
    } else if (ok) {
        s.home_still.have = false;
        wait_for(S_STILL, s.p.still_ms);
        still_check();
    } else {
        fail_counted();
    }
}

static bool asking(void)
{
    return s.step == S_INIT || s.step == S_HOME10;
}


static void on_due(void)
{
    switch (s.step) {
    case S_RAIL_LOGIC:
        bsk_phy_rail(BSK_RAIL_MOTOR, true);
        settle(S_RAIL_MOTOR, RAIL_MS);
        break;
    case S_RAIL_MOTOR:
        if (!s.vd_on) {
            bsk_phy_vd(VD_HZ);
            s.vd_on = true;
        }
        bsk_phy_lines(true);
        bsk_phy_body_cs(false);
        settle(S_HS_LOW, HS_LOW_MS);
        break;
    case S_HS_LOW:
        bsk_phy_body_cs(true);
        s.hs_body_up = acted();
        settle(S_HS_UP, s.p.handshake_ms);
        break;
    case S_HS_UP:
        bsk_journal_handshake(BSK_HS_NEVER_HIGH, 0);
        bsk_phy_body_cs(false);
        to_identifying();
        break;
    case S_HS_HOLD:
        bsk_phy_body_cs(false);
        settle(S_HS_DOWN, s.p.handshake_ms);
        break;
    case S_HS_DOWN:
        bsk_journal_handshake(BSK_HS_STUCK_HIGH, s.hs_up_us);
        to_identifying();
        break;
    case S_FIRST05:
        probe();
        break;
    case S_PROBE05:
        fail_counted();
        break;
    case S_HOME_PAUSE:
        s.step = S_HOME10;
        s.due = UINT64_MAX;
        /* Immediate request failure is consumed by advance's transaction-result path. */
        (void)bsk_txn_request(HOME10, sizeof HOME10, s.p.home_ms, s.now);
        break;
    case S_STILL:
        if (still(&s.home_still, s.now)) boot_end();
        else fail_counted();
        break;
    case S_MARK:
        boot_decide("timeout");
        break;
    case S_WATCH:
        if (s.now < s.t05 + lost_us()) {
            lens_rx_stale(0x06);
            watch_due();
            break;
        }
        if (s.now < s.t06 + lost_us()) {
            lens_rx_stale(0x05);
            /* Recompute the mark key after invalidating 0x05 so a stale focal key is not
             * published. */
            mark_frame(0x05);
            watch_due();
            break;
        }
        if (s.state == SESSION_FAULT) {
            fault_silent();
            break;
        }
        motion_leave(E_LOST);
        forget();
        fail_counted();
        break;
    /* Telemetry loss does not cut rails: it is not a hardware-removal event, and the powered lens
     * keeps its ring driving focus. Retry through POWERING without forcing a power cycle; the
     * physical interlock still owns removal cutoff. */
    case S_REC_WAIT:
        to_powering();
        break;
    default:
        break;
    }
}

/* Perform one available transition at historical session time; run() repeats until no immediate
 * progress remains. */
static bool advance(void)
{
    if (s.state == SESSION_OFF && s.present && !s.held) {
        to_powering();
        return true;
    }
    bsk_txn_tick(s.now);
    motion_q_end(s.now);
    switch (s.step) {
    case S_HS_UP:
        if (s.lens_cs) {
            s.hs_up_us = s.now > s.hs_body_up ? s.now - s.hs_body_up : 0;
            settle(S_HS_HOLD, HS_HOLD_MS);
            return true;
        }
        break;
    case S_HS_DOWN:
        if (!s.lens_cs) {
            bsk_journal_handshake(BSK_HS_OK, s.hs_up_us);
            to_identifying();
            return true;
        }
        break;
    case S_FIRST05:
        if (lens_rx()->have05) {
            probe();
            return true;
        }
        break;
    case S_PROBE05:
        if (lens_rx()->have05) {
            served();
            return true;
        }
        break;
    case S_MARK:
        /* The first 0x05 can precede its paired 0x06; require the latter before planning a
         * measured-range return. */
        mark_poll();
        if (!mark_loading() && lens_rx()->have06) {
            boot_decide(mark_failed() ? "storeer" : "nomark");
            return true;
        }
        break;
    case S_WATCH:
        if (s.state == SESSION_RESTORING) {
            restore_step_t r = restore_track(s.now);
            if (r == RESTORE_END) to_ready();
            if (r != RESTORE_WAIT) return true;
        }
        if (cmd_custom_poll()) return true;
        break;
    default:
        if (asking() && (bsk_txn_state() == TXN_DONE || bsk_txn_state() == TXN_FAILED)) {
            bool ok = bsk_txn_state() == TXN_DONE;
            bsk_err_t why = bsk_txn_error();
            bsk_txn_ack();
            on_reply(ok, bsk_txn_reply(), why);
            return true;
        }
        break;
    }
    if (motion_expire(s.now)) return true;
    if (s.now >= s.due) {
        on_due();
        return true;
    }
    return false;
}

static uint64_t next_due(void)
{
    uint64_t t = bsk_txn_next();
    if (motion_due() < t) t = motion_due();
    return s.due < t ? s.due : t;
}

static void run(uint64_t t)
{
    for (;;) {
        uint64_t d;
        if (advance()) continue;
        d = next_due();
        if (d > t || d <= s.now) break;
        s.now = d;
    }
    if (t > s.now) s.now = t;
}


static void on_frame(const bsk_frame_t *f, uint64_t t)
{
    uint8_t type = lens_rx_frame(f);
    mark_frame(type);
    if (s.step == S_WATCH && (type == 0x05 || type == 0x06)) {
        if (type == 0x05) s.t05 = t;
        else s.t06 = t;
        watch_due();
    }
    if (s.step == S_STILL && (type == 0x05 || type == 0x06)) still_check();
    ring_frame(type, t, s.state == SESSION_READY && !motion_busy());
    motion_frame(type, s.now);
    /* Process button release after movement, allowing a command completed by this frame to clear
     * admission first. */
    if (type == 0x05) cmd_button(t);
}

static void on_event(const bsk_phy_event_t *e)
{
    bsk_txn_on_event(e);
    if (e->kind == BSK_PHY_FRAME) bsk_journal_rx(&e->u.frame, e->t_us);
    else if (e->kind == BSK_PHY_ERROR) bsk_journal_error(e->u.err, &e->u.raw, e->t_us);
    switch (e->kind) {
    case BSK_PHY_PRESENCE:
        bsk_journal_xdetect(e->u.present, e->t_us);
        s.present = e->u.present;
        if (!s.present && s.state != SESSION_OFF) to_off();
        break;
    case BSK_PHY_BOUNCE:
        bsk_journal_xdetect_bounce(e->t_us);
        break;
    /* Rail fault reports are diagnostic only; they do not trigger a session power decision. */
    case BSK_PHY_FAULT:
        bsk_journal_rail_fault(e->u.fault.rail, e->u.fault.active, e->u.fault.on, e->t_us);
        break;
    case BSK_PHY_LENS_CS:
        s.lens_cs = e->u.level;
        break;
    case BSK_PHY_FRAME:
        on_frame(&e->u.frame, e->t_us);
        break;
    default:
        break;
    }
}


void bsk_session_params_default(bsk_session_params_t *p)
{
    p->handshake_ms = 500;
    p->init_ms = 300;
    p->name_ms = 300;
    p->info_ms = 400;
    p->init_home_ms = 8000;
    p->home_ms = 20000;
    p->still_ms = 3000;
    p->first05_ms = 500;
    p->probe05_ms = 300;
    p->retry_wait_ms = 3000;
    p->lost_ms = 2000;
    p->keep = NULL;
    p->warm = false;
}

void bsk_session_init(const bsk_session_params_t *p)
{
    memset(&s, 0, sizeof s);
    s.p = *p;
    s.state = SESSION_OFF;
    s.due = UINT64_MAX;
    restore_init(p->keep, p->warm);
    motion_init();
    ring_init();
    mark_init();
    cmd_init();
    init_params(p);
    forget();
    bsk_txn_late_clear();
}

/* Frame processing and ISR edge timestamps can enter the queue out of chronological order.
 * Record count and largest backward gap for DEBUG without sorting or rewriting event timestamps. */
static void ev_order(uint64_t t)
{
    if (t < s.ev_t) {
        s.ev_back++;
        if (s.ev_t - t > s.ev_back_us) s.ev_back_us = (uint32_t)(s.ev_t - t);
    }
    s.ev_t = t;
}

/* Limit each step's PHY work so HOST and LED regain control. If the budget is exhausted, defer
 * run(now_us) too: unread events must have a chance to satisfy pending deadlines.
 * Save recovery intent before processing events that may report loss and forget the session.
 * Clock semantics are in bsk_session.h; ev_order only measures backward timestamps, it does not
 * sort them. */
void bsk_session_step(uint64_t now_us)
{
    bsk_phy_event_t e;
    unsigned n = 0;
    s.real = now_us;
    if (s.state == SESSION_READY) restore_note();
    bsk_txn_real(now_us);
    while (n < STEP_EVENTS && bsk_phy_poll(&e)) {
        n++;
        ev_order(e.t_us);
        /* Run work due before the event; s.now is at least e.t_us on return. */
        run(e.t_us);
        on_event(&e);
        run(e.t_us);
    }
    if (n < STEP_EVENTS) run(now_us);
    mark_poll();
    /* Resolve persistence completion after collecting STORE results, even outside READY. */
    cmd_mark_poll(s.now);
}

void bsk_session_real(uint64_t now_us) { s.real = now_us; }

uint64_t bsk_session_next(void)
{
    uint64_t d = s.state == SESSION_OFF && s.present && !s.held ? s.now : next_due();
    /* Mark-command deadlines are serviced at step end, outside run(). */
    if (cmd_mark_due() < d) d = cmd_mark_due();
    return d < s.now ? s.now : d;
}

/* Validity is part of bsk_status_t's contract. In particular, CAP_LIMITS_REPORTED advertises a
 * decoded position sample, not a usable tightened range; LED consumes it independently of READY. */
void bsk_session_status(bsk_status_t *st)
{
    const lens_rx_t *l = lens_rx();
    memset(st, 0, sizeof *st);
    st->session_state = (uint8_t)s.state;
    st->motion_state = (uint8_t)motion_state();
    st->moving = motion_moving();
    st->held = s.held;
    st->position_valid = s.state == SESSION_READY && l->have06;
    st->focus_position = l->pos;
    st->limits_valid = l->lim;
    st->focus_min = l->fmin;
    st->focus_max = l->fmax;
    st->lens_id_product = l->lens_type2;
    st->aperture_current = l->ap;
    st->aperture_min = l->ap_min;
    st->aperture_max = l->ap_max;
    st->capabilities = l->have08 ? CAP_APERTURE : 0;
    if (l->have06) st->capabilities |= CAP_LIMITS_REPORTED;
    memcpy(st->lens_name, l->name, sizeof st->lens_name);
    st->last_error = s.last_error;
    {
        bsk_mark_t m;
        st->mark_valid = mark_get(&m);
        st->mark_position = st->mark_valid ? m.position : 0;
    }
    st->mark_sets = mark_sets();
    st->mark_clears = mark_clears();
    st->stop_unconfirmed = motion_unconfirmed();
    st->ring = (uint8_t)ring_role();
    /* Offset 62 bits 0-1: 3 MF, 1 AF; another value, or a last 0x05 without offset 62, unknown.
     * Offset 64 bit 4: stabilizer, unknown if the last 0x05 lacks it. */
    st->mf = !l->have62 ? BSK_UNKNOWN : (l->o62 & 3) == 3 ? BSK_YES : (l->o62 & 3) == 1 ? BSK_NO : BSK_UNKNOWN;
    st->oss = !l->have64 ? BSK_UNKNOWN : l->o64 & 0x10 ? BSK_YES : BSK_NO;
}

void bsk_session_debug(bsk_session_debug_t *d)
{
    bsk_phy_stats_t p;
    bsk_txn_late_t l = bsk_txn_late();
    bsk_phy_stats(&p);
    d->evq_drop = p.evq_drop;
    d->ev_back = s.ev_back;
    d->ev_back_us = s.ev_back_us;
    d->tx_wait_us = p.tx_wait_us;
    d->tx_timeout = p.tx_timeout;
    d->pair_late = l.n;
    d->pair_late_us = l.max_us;
    d->fault_motor = p.fault_motor;
    d->fault_logic = p.fault_logic;
    d->nvs = bsk_store_nvs();
}


bsk_session_state_t session_state(void) { return s.state; }
bsk_err_t session_last_error(void) { return s.last_error; }
uint64_t session_now(void) { return s.now; }

void session_attach(void)
{
    s.held = false;
    s.fails = 0;
    /* An explicit restart chooses the stored mark, not the interrupted movement's recovery
     * target. */
    restore_drop();
    if (s.present) to_powering();
}

void session_detach(void)
{
    to_off();
    s.held = true;
}

void session_clear_fault(void)
{
    if (s.state == SESSION_FAULT) to_off();
}

void session_restore_stop(void)
{
    restore_stop();
    to_ready();
}

bool bsk_session_ack(bsk_ack_t *a)
{
    if (s.ack_n == 0) return false;
    *a = s.acks[s.ack_head];
    s.ack_head = (s.ack_head + 1) % ACK_CAP;
    s.ack_n--;
    return true;
}
