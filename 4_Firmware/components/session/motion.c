/* MOTION (motion.h): commanded movement and stop confirmation, tracked from decoded lens state.
 * restore.c owns approach planning; cmd.c admits commands by state, motion_admit judges their
 * target. The retry/acknowledgement ambiguity is handled in mv_frame. */
#include "motion.h"

#include <string.h>

#include "bsk_journal.h"
#include "bsk_txn.h"
#include "drive.h"
#include "lens_rx.h"
#include "sends.h"
#include "still.h"

#define MS             1000u
#define START_MS       1000u  /* Startup observation window per goto attempt. */
#define MOVE_STILL_MS  10000u /* Settling deadline after movement begins. */
/* Stop-confirmation window per 0x1C: longer than the AF 135's 1.2 s forced-stop interval
 * (7_Docs/E-Mount/samyang.md § 4.5). */
#define STOP_MS        1500u

static struct {
    bsk_motion_state_t state;
    uint16_t target, pos0;
    uint16_t prev06;
    bool     move_nz;
    uint8_t  sends;                   /* 0x1D attempt count for this goto. */
    /* COMMANDED but not yet submitted to drive: waiting for stop monitoring to finish. */
    bool     wait;
    /* Startup or settling deadline; UINT64_MAX while inactive or waiting for stop. */
    uint64_t due;
    /* Track movement stillness independently of startup homing. */
    still_t  still;

    /* Host/button movement command awaiting its final acknowledgement. */
    bool     busy;
    uint32_t busy_seq;

    uint8_t  stop_sends;              /* Stop attempts; zero disables monitoring. */
    /* This stop belongs to a tracked command; meaningful only while monitoring. */
    bool     stop_tracked;
    /* Tracked stops abandoned without confirmation; retained across session forget. */
    uint16_t unconfirmed;
    uint64_t stop_due;                /* UINT64_MAX when stop monitoring is disabled. */
    /* Independent stillness window starting with stop, not the earlier movement. */
    still_t  stop_still;

    /* Deferred q acknowledgements indexed by TRANSACTION held-send slot. motion_q_end completes
     * them when the original send finishes. */
    bool     q_held[BSK_TXN_HELD_MAX];
    uint32_t q_seq[BSK_TXN_HELD_MAX];
} m;

static void stop_watch(uint8_t sends, uint64_t now)
{
    m.stop_sends = sends;
    m.stop_due = sends ? now + (uint64_t)STOP_MS * MS : UINT64_MAX;
    m.stop_still.have = false;
}

/* Only COMMANDED may retain a waiting goto; leaving it must cancel m.wait so an abort cannot
 * later launch that target. */
static void motion(bsk_motion_state_t st)
{
    if (m.state != st) bsk_journal_motion((uint8_t)st);
    m.state = st;
    m.wait = m.wait && st == MOTION_COMMANDED;
}

bool motion_moving(void) { return m.state == MOTION_COMMANDED || m.state == MOTION_MOVING || m.state == MOTION_SETTLING; }

static void cmd_end(bsk_ack_result_t r, bsk_err_t why)
{
    if (!m.busy) return;
    m.busy = false;
    session_ack(m.busy_seq, r, why);
}

static void mv_end(bsk_motion_state_t st, bsk_ack_result_t r, bsk_err_t why)
{
    motion(st);
    m.due = UINT64_MAX;
    cmd_end(r, why);
}

/* Restart stillness tracking when movement begins; pre-start stationary samples must not count
 * towards arrival. */
static void mv_moving(uint64_t now)
{
    motion(MOTION_MOVING);
    m.due = now + (uint64_t)MOVE_STILL_MS * MS;
    m.still.have = false;
}

static void mv_settling(uint64_t due)
{
    motion(MOTION_SETTLING);
    m.due = due;
}

static void mv_send(uint64_t now)
{
    m.wait = false;
    drive_goto(m.target);
    m.sends = 1;
    m.pos0 = m.prev06 = lens_rx()->pos;
    m.move_nz = false;
    m.still.have = false;
    m.due = now + (uint64_t)START_MS * MS;
}

/* Re-admit a tracked goto (host or button) at each 0x1D the SESSION emits: the deferred start
 * (stop_end) and every retry (motion_expire). Limits that narrowed around the target or became
 * unknown (lim false) do not guarantee lens_rx's 5-step margin, so the 0x1D is not sent.
 * Restoration is untracked and not re-admitted: restore.c (changed()) abandons it on different
 * limits before any retry, since restore_track runs before motion_expire in each step. TRANSACTION
 * repeating a 0x1D after a failed 0x04 (drive_goto_failed) is not a SESSION emission. */
static bool aim_ok(void) { return !m.busy || motion_admit(m.target); }

/* Stop monitoring ended: release the waiting goto if its target is still admitted; otherwise it
 * ends STALLED with nothing emitted, neither 0x1D nor 0x1C. */
static void stop_end(uint64_t now)
{
    stop_watch(0, now);
    if (!m.wait) return;
    if (aim_ok()) mv_send(now);
    else mv_end(MOTION_STALLED, ACK_FAILED, E_STALL);
}

/* The AF 135 can process 0x1D before 0x1C in one cycle, cancelling the new goto or postponing stop
 * (7_Docs/E-Mount/samyang.md § 2.4, § 4.1, § 4.5). Keep the goto COMMANDED without a deadline
 * until stop_end confirms or abandons the preceding stop. */
static void mv_start(uint16_t target, uint64_t now)
{
    motion(MOTION_COMMANDED);
    m.target = target;
    /* Initial position exposed by motion_aim; refreshed when drive receives the target. */
    m.pos0 = lens_rx()->pos;
    if (m.stop_sends) m.wait = true;
    else mv_send(now);
}

/* A replacement 0x1D can acknowledge the displaced command. After a retry or failed carrying
 * frame, an acknowledgement alone must not turn a stalled COMMANDED goto into an arrival.
 * Require movement evidence, or target equality plus stillness; once MOVING, ordinary settling
 * applies without a target-equality requirement. */
static void mv_frame(uint8_t type, bool acked, uint64_t now)
{
    const lens_rx_t *l = lens_rx();
    if (type == 0x05 && l->move != 0) m.move_nz = true;
    if (m.state == MOTION_COMMANDED) {
        if ((type == 0x06 && l->pos != m.pos0) || (type == 0x05 && l->move != 0)) mv_moving(now);
        else if (acked && m.sends == 1 && !drive_goto_failed())
            mv_settling(now + (uint64_t)MOVE_STILL_MS * MS);
        else if (l->pos == m.target && still(&m.still, now)) mv_end(MOTION_ARRIVED, ACK_COMPLETED, E_OK);
    }
    if (m.state == MOTION_MOVING) {
        if (acked || (type == 0x05 && m.move_nz && l->move == 0) ||
            (type == 0x06 && !m.move_nz && l->pos == m.prev06))
            mv_settling(m.due);
    } else if (m.state == MOTION_SETTLING && still(&m.still, now)) {
        mv_end(MOTION_ARRIVED, ACK_COMPLETED, E_OK);
    }
    if (type == 0x06) m.prev06 = l->pos;
}


void motion_init(void) { memset(&m, 0, sizeof m); }

void motion_forget(void)
{
    drive_forget();                   /* Caller has already stopped the transaction loop. */
    motion(MOTION_IDLE);
    m.due = UINT64_MAX;
    stop_watch(0, 0);
    /* Complete held stops as E_ABORTED after loop shutdown, rather than leaving host replies
     * pending. */
    motion_q_end(0);
}

bsk_motion_state_t motion_state(void) { return m.state; }

bool motion_busy(void) { return m.busy; }

bool motion_aim(uint16_t *target, uint16_t *from)
{
    if (!m.busy) return false;
    *target = m.target;
    *from = m.pos0;
    return true;
}

uint16_t motion_unconfirmed(void) { return m.unconfirmed; }

bool motion_admit(int64_t target)
{
    const lens_rx_t *l = lens_rx();
    return l->lim && target >= l->fmin && target <= l->fmax;
}

void motion_command(const bsk_cmd_t *c, uint64_t now)
{
    int64_t target = c->op == CMD_FOCUS_MOVE ? (int64_t)lens_rx()->pos + c->arg : (int64_t)c->arg;
    if (!motion_admit(target)) {
        session_ack(c->seq, ACK_REJECTED, E_LIMIT);
        return;
    }
    session_ack(c->seq, ACK_ACCEPTED, E_OK);
    m.busy = true;
    m.busy_seq = c->seq;
    mv_start((uint16_t)target, now);
}

void motion_restore(uint16_t target, uint64_t now) { mv_start(target, now); }

/* Withdraw the target and mark current movement ABORTED even if stop transmission fails. q
 * reports that first send outcome separately from later physical stop confirmation. */
bsk_err_t motion_stop(uint64_t now)
{
    /* A repeated q still monitors the original tracked movement. */
    m.stop_tracked = m.busy || (m.stop_sends && m.stop_tracked);
    bsk_err_t e = drive_stop();
    if (motion_moving()) mv_end(MOTION_ABORTED, ACK_FAILED, E_ABORTED);
    /* Immediate send failure is reported to q; disable this stop monitor even though E_BUS
     * cannot rule out partial transmission. */
    stop_watch(e == E_OK ? 1 : 0, now);
    return e;
}

/* Complete q on the original stop-send result. Start monitoring from successful completion, or
 * release a waiting goto on failure. Do not rearm old stop monitoring after another goto has
 * already been released; that could send 0x1C after the new 0x1D. */
static void q_sent(uint32_t seq, bsk_err_t e, uint64_t now)
{
    if (!motion_moving() || m.wait) {
        if (e == E_OK) stop_watch(1, now);
        else stop_end(now);
    }
    session_ack(seq, e == E_OK ? ACK_COMPLETED : ACK_FAILED, e);
}

void motion_q(uint32_t seq, uint64_t now)
{
    uint8_t k;
    bsk_err_t e = motion_stop(now);
    if (e == E_OK && drive_stop_held(&k)) {
        m.q_held[k] = true;
        m.q_seq[k] = seq;
        return;
    }
    q_sent(seq, e, now);
}

void motion_q_end(uint64_t now)
{
    bsk_err_t e;
    for (uint8_t k = 0; k < BSK_TXN_HELD_MAX; k++) {
        if (!m.q_held[k] || !drive_stop_end(k, &e)) continue;
        m.q_held[k] = false;
        q_sent(m.q_seq[k], e, now);
    }
}

void motion_leave(bsk_err_t why) { cmd_end(ACK_FAILED, why); }

/* Accept stillness for lenses without a usable stop acknowledgement; startup homing has its own
 * monitor. */
static bool stopped(uint64_t now) { return lens_rx()->ack1c || still(&m.stop_still, now); }

/* Do not feed the frame that ends stop monitoring into the waiting goto: any 1D acknowledgement
 * in it belongs to the old movement, before the new target was submitted. */
void motion_frame(uint8_t type, uint64_t now)
{
    if (type != 0x05 && type != 0x06) return;
    if (motion_moving() && !m.wait) mv_frame(type, lens_rx()->ack1d, now);
    if (m.stop_sends && stopped(now)) stop_end(now);
}

uint64_t motion_due(void) { return m.stop_due < m.due ? m.stop_due : m.due; }

/* Retry stop after each unconfirmed window; on final give-up increment unconfirmed only for a
 * tracked host/button movement. */
static void stop_expire(uint64_t now)
{
    if (m.stop_sends < SENDS) {
        uint8_t n = (uint8_t)(m.stop_sends + 1);
        bsk_journal_resend(0x1C, n, E_TIMEOUT);
        /* Continue monitoring after a retry regardless of its immediate send result. */
        (void)drive_stop();
        /* Keep the stillness history from the first stop attempt across retries. */
        m.stop_sends = n;
        m.stop_due = now + (uint64_t)STOP_MS * MS;
    } else {
        bsk_journal_giveup(0x1C, E_TIMEOUT);
        if (m.stop_tracked) m.unconfirmed++;
        stop_end(now);
    }
}

/* Retry 0x1D only at the startup-failure boundary, never speculatively while progress is
 * visible. After retries, a retry refused by aim_ok, or settling timeout, withdraw any attached
 * target and request stop because a stalled lens can resume later.
 * Unlike q, STALLED keeps stop monitoring even after an immediate send failure: there is no
 * separate stop command response to report it through. */
bool motion_expire(uint64_t now)
{
    if (now >= m.stop_due) {
        stop_expire(now);
        return true;
    }
    if (now < m.due) return false;
    if (m.state == MOTION_COMMANDED && m.sends < SENDS && aim_ok()) {
        m.sends++;
        bsk_journal_resend(0x1D, m.sends, E_TIMEOUT);
        drive_goto(m.target);
        m.due = now + (uint64_t)START_MS * MS;
        return true;
    }
    /* A retry refused by aim_ok is not a give-up after three sends; the journal reports it as
     * motion stalled. */
    if (m.state == MOTION_COMMANDED && m.sends >= SENDS) bsk_journal_giveup(0x1D, E_TIMEOUT);
    (void)drive_stop();
    /* An earlier 0x1D may have been received, so stop the lens even for a refused target. */
    stop_watch(1, now);
    m.stop_tracked = m.busy;
    mv_end(MOTION_STALLED, ACK_FAILED, E_STALL);
    return true;
}
