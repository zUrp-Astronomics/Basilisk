/* The command box of SESSION: admission of host commands (bsk_session_command) and of the barrel
 * button's gestures, the lens Custom service request, and the completion of mark writes. Motion or
 * Custom (one in-flight slot) and mark persistence have separate pending-operation state. */
#include "cmd.h"

#include <string.h>

#include "bsk_journal.h"
#include "bsk_store.h"
#include "bsk_txn.h"
#include "init.h"
#include "lens_rx.h"
#include "mark.h"
#include "motion.h"
#include "ring.h"

static void reject(const bsk_cmd_t *c, bsk_err_t why) { session_ack(c->seq, ACK_REJECTED, why); }

/* Allow time for the 135's deferred Custom reply, including flash programming for P/38. This is
 * a selected timeout, not a measured device upper bound (7_Docs/E-Mount/samyang.md § 6.1, § 6.3). */
#define CUSTOM_MS 1000u

/* The 135's service message, request and reply (samyang.md § 6.1): header 0x40, MainCmd and
 * subcommand, then BSK_CUSTOM_DATA data bytes. Owned here only: bench_core judges the 0x40 length
 * by its own rule, not derived from this one, so it catches an error in this constructor. */
#define CUSTOM_HEAD 3u
#define CUSTOM_LEN  (CUSTOM_HEAD + BSK_CUSTOM_DATA)

/* A CUSTOM reply can arrive arbitrarily late (no bound on the delay is established), after another
 * identical request, and the protocol cannot tell them apart (bsk_txn.h). The channel is
 * desynchronized when a request times out, fails after writing (E_BUS_WRITTEN: the frame may have
 * left, bsk_phy.h), or is still awaiting its reply when the session is forgotten. A send that
 * wrote nothing (E_BUS), was refused by bench_core (E_FORBIDDEN) or was abandoned before leaving
 * (E_ABORTED) cannot draw a reply and does not desynchronize.
 * Further CUSTOM requests are rejected with E_DESYNC until rails are cut. Recovery keeps lens
 * power, so it cannot clear a pending device reply. No speculative resynchronization command is
 * sent: the conditions it would rely on are manufacturer-specific and known from static analysis
 * only. */
static struct {
    bool     wait;
    bool     desync;
    uint32_t seq;
    uint8_t  data[BSK_CUSTOM_DATA];
} cu;

/* Whether a CUSTOM request that failed with e may still draw a reply (cu, above). */
static bool reply_may_come(bsk_err_t e) { return e == E_TIMEOUT || e == E_BUS_WRITTEN; }

/* The mark gesture being served (CMD_SET_MARK, CMD_CLEAR_MARK, long press) until its write result
 * or deadline: final acknowledgement for seq, or the `* btn` line for the button (board). Only
 * one: mark.c refuses a gesture while the previous write awaits its result or that result is
 * unread here (mark_written), so the served gesture always receives it. It outlives session
 * changes and excludes no other command: no host line arrives during its deferred reply
 * (bsk_host.h), and a short button press goes to the stored mark. */
static struct {
    bool     wait;
    bool     board;
    uint32_t seq;
    uint64_t due;
} mk;

/* HOST maps non-READY wire responses from the published session state; these internal rejection
 * reasons need not match those response strings. */
static bsk_err_t not_ready(void) { return session_state() == SESSION_FAULT ? session_last_error() : E_BUSY; }

/* Check init_homing only in IDENTIFYING, where that state is meaningful. Homing cannot be
 * interrupted by q. */
static void stop(const bsk_cmd_t *c)
{
    if (session_state() == SESSION_HOMING ||
        (session_state() == SESSION_IDENTIFYING && init_homing())) {
        reject(c, E_BUSY);
        return;
    }
    session_ack(c->seq, ACK_ACCEPTED, E_OK);
    /* Send 0x1C even when no movement is currently tracked. */
    if (session_state() == SESSION_READY) {
        motion_q(c->seq, session_now());
    } else if (session_state() == SESSION_RESTORING) {
        /* Leave RESTORING even if the stop send fails: its pending target has already been
         * withdrawn. */
        motion_q(c->seq, session_now());
        session_restore_stop();
    } else {
        session_ack(c->seq, ACK_COMPLETED, E_OK);
    }
}

/* Shared aperture path for host commands and ring input. Clamp only with a known 0x08 range;
 * treating an unknown range as [0,0] would inject invalid code zero. */
void session_aperture(int32_t code)
{
    const lens_rx_t *l = lens_rx();
    if (!l->have08) return;
    if (code < l->ap_min) code = l->ap_min;
    if (code > l->ap_max) code = l->ap_max;
    session_aperture_hold((uint16_t)code);
}

static void aperture_cmd(const bsk_cmd_t *c)
{
    const lens_rx_t *l = lens_rx();
    if (session_state() != SESSION_READY) {
        reject(c, not_ready());
        return;
    }
    if (!l->have08) {
        reject(c, E_NOCAP);
        return;
    }
    session_ack(c->seq, ACK_ACCEPTED, E_OK);
    session_aperture(c->arg);
    session_ack(c->seq, ACK_COMPLETED, E_OK);
}

static void mark_fly(bool board, uint32_t seq)
{
    mk.wait = true;
    mk.board = board;
    mk.seq = seq;
    mk.due = session_now() + (uint64_t)BSK_STORE_WRITE_MS * 1000u;
    /* mark.c may already have collected the store result during submission. */
    cmd_mark_poll(session_now());
}

void cmd_mark_poll(uint64_t now)
{
    bool ok = false;
    bsk_err_t e;
    /* A write result arriving after its deadline is read without acknowledgement (mark.c has
     * counted and journaled it); left unread, it would make mark.c refuse every later gesture. */
    if (!mk.wait) {
        (void)mark_written(&ok);
        return;
    }
    if (!mark_written(&ok) && now < mk.due) return;
    mk.wait = false;
    e = ok ? E_OK : E_STORE;
    if (mk.board) bsk_journal_btn(BSK_BTN_LONG, ok ? BSK_BTN_OK : BSK_BTN_ER, ok ? NULL : bsk_err_token(e));
    else session_ack(mk.seq, ok ? ACK_COMPLETED : ACK_FAILED, e);
}

uint64_t cmd_mark_due(void) { return mk.wait ? mk.due : UINT64_MAX; }

void cmd_init(void)
{
    memset(&mk, 0, sizeof mk);
    /* Board initialization cuts rails before session initialization, so a prior CUSTOM reply
     * cannot survive this reset. */
    memset(&cu, 0, sizeof cu);
}

void cmd_rails_cut(void) { cu.desync = false; }

static void mark_cmd(const bsk_cmd_t *c)
{
    bsk_err_t e;
    if (session_state() != SESSION_READY) {
        reject(c, not_ready());
        return;
    }
    e = c->op == CMD_SET_MARK ? mark_set(c->arg) : mark_clear();
    if (e != E_OK) {
        reject(c, e);
        return;
    }
    session_ack(c->seq, ACK_ACCEPTED, E_OK);
    mark_fly(false, c->seq);
}

static void focus(const bsk_cmd_t *c)
{
    if (session_state() != SESSION_READY) {
        reject(c, not_ready());
        return;
    }
    motion_command(c, session_now());
}

/* CMD_LENS_CUSTOM arg domain (bsk_contract.h): < 0 reads; otherwise high << 4 | low, each 0, 1
 * or 2. Judged on the int32_t itself, before any narrowing: a larger arg truncated to one byte
 * would land on an admitted configuration it does not name (20000 would become data byte 0x50). */
static bool custom_arg_ok(int32_t arg) { return arg < 0 || ((arg >> 4) <= 2 && (arg & 0x0F) <= 2); }

/* Reject a command outside its contract at the box entry, before state and pending-command checks:
 * nothing is done or sent, and nothing is silently ignored or clamped. An op the session does not
 * serve (outside the enum, or CMD_HOME and CMD_RING_SET, which no line submits, bsk_contract.h):
 * E_NOCAP; a CMD_LENS_CUSTOM arg outside its domain: E_LIMIT. */
static bsk_err_t malformed(const bsk_cmd_t *c)
{
    switch (c->op) {
    case CMD_ATTACH:
    case CMD_DETACH:
    case CMD_FOCUS_GOTO:
    case CMD_FOCUS_MOVE:
    case CMD_FOCUS_STOP:
    case CMD_APERTURE_SET:
    case CMD_CLEAR_FAULT:
    case CMD_CLEAR_MARK:
    case CMD_SET_MARK:
        return E_OK;
    case CMD_LENS_CUSTOM:
        return custom_arg_ok(c->arg) ? E_OK : E_LIMIT;
    default:
        return E_NOCAP;
    }
}

/* Class-2 request [0x40]['P'][subcommand][16 data bytes] (samyang.md § 6.1). arg < 0 reads
 * with P/FA, data 0x00 (JIG branch; never 0x53, which selects MTF, § 6.3); otherwise P/38,
 * the authorized Custom-write exception, data 0x30 + arg, computed unsigned on an arg already in
 * its domain (malformed). bench_core rechecks the emitted byte independently. An immediate send
 * failure is rejected with its error, desynchronizing when the frame may have left. Pending until
 * cmd_custom_poll. */
static void custom_cmd(const bsk_cmd_t *c)
{
    uint8_t m[CUSTOM_LEN] = {0x40, 'P', 0xFA};
    if (session_state() != SESSION_READY) {
        reject(c, not_ready());
        return;
    }
    if (init_lens() != BSK_BENCH_SAMYANG135) {
        reject(c, E_NOCAP);
        return;
    }
    if (cu.desync) {
        reject(c, E_DESYNC);
        return;
    }
    if (c->arg >= 0) {
        m[2] = 0x38;
        m[CUSTOM_HEAD] = (uint8_t)(0x30u + (uint32_t)c->arg);
    }
    if (bsk_txn_request(m, sizeof m, CUSTOM_MS, session_now()) == TXN_FAILED) {
        if (reply_may_come(bsk_txn_error())) cu.desync = true;
        reject(c, bsk_txn_error());
        bsk_txn_ack();
        return;
    }
    session_ack(c->seq, ACK_ACCEPTED, E_OK);
    cu.wait = true;
    cu.seq = c->seq;
}

/* The reply is deferred: 19 bytes, MainCmd and SubCmd echoed then 16 data bytes (samyang.md
 * § 6.1). Another 0x40 does not end the request (TRANSACTION matches MainCmd and subcommand,
 * bsk_txn.h); waiting continues until the reply or the deadline. A 135 only sends other 0x40s to
 * this board if another master armed them in its RAM since its last power cut (§ 6.3 to § 6.6):
 * this board only sends P/FA and P/38. A reply too short for its data
 * fails with E_FRAMING and returns no bytes. */
bool cmd_custom_poll(void)
{
    const bsk_frame_t *r = bsk_txn_reply();
    bsk_txn_state_t t = bsk_txn_state();
    if (!cu.wait || (t != TXN_DONE && t != TXN_FAILED)) return false;
    cu.wait = false;
    if (t == TXN_FAILED) {
        if (reply_may_come(bsk_txn_error())) cu.desync = true;
        session_ack(cu.seq, ACK_FAILED, bsk_txn_error());
    } else if (r->len < CUSTOM_LEN) {
        session_ack(cu.seq, ACK_FAILED, E_FRAMING);
    } else {
        memcpy(cu.data, r->msg + CUSTOM_HEAD, sizeof cu.data);
        session_ack(cu.seq, ACK_COMPLETED, E_OK);
    }
    bsk_txn_ack();
    return true;
}

/* Loop shutdown has already failed held requests with E_ABORTED. A request still WAIT was
 * emitted, so its late reply requires the desync latch described above. */
void cmd_forget(void)
{
    if (cu.wait && bsk_txn_state() == TXN_WAIT) cu.desync = true;
    if (cu.wait) session_ack(cu.seq, ACK_FAILED, E_ABORTED);
    cu.wait = false;
}

void bsk_session_custom_data(uint8_t data[BSK_CUSTOM_DATA]) { memcpy(data, cu.data, sizeof cu.data); }

void bsk_session_command(const bsk_cmd_t *c)
{
    bsk_err_t e = malformed(c);
    if (e != E_OK) {
        reject(c, e);
        return;
    }
    if (c->op == CMD_FOCUS_STOP) {
        stop(c);
        return;
    }
    if (motion_busy() || cu.wait) {
        reject(c, E_BUSY);
        return;
    }
    switch (c->op) {
    case CMD_FOCUS_GOTO:
    case CMD_FOCUS_MOVE:
        focus(c);
        break;
    case CMD_APERTURE_SET:
        aperture_cmd(c);
        break;
    case CMD_SET_MARK:
    case CMD_CLEAR_MARK:
        mark_cmd(c);
        break;
    case CMD_ATTACH:
        session_ack(c->seq, ACK_ACCEPTED, E_OK);
        session_attach();
        session_ack(c->seq, ACK_COMPLETED, E_OK);
        break;
    case CMD_DETACH:
        if (session_state() != SESSION_READY && session_state() != SESSION_FAULT && session_state() != SESSION_OFF) {
            reject(c, E_BUSY);
            break;
        }
        session_ack(c->seq, ACK_ACCEPTED, E_OK);
        session_detach();
        session_ack(c->seq, ACK_COMPLETED, E_OK);
        break;
    case CMD_LENS_CUSTOM:
        custom_cmd(c);
        break;
    /* session_clear_fault acts only in FAULT; the command is acknowledged even if it has no
     * effect. */
    case CMD_CLEAR_FAULT:
        session_ack(c->seq, ACK_ACCEPTED, E_OK);
        session_clear_fault();
        session_ack(c->seq, ACK_COMPLETED, E_OK);
        break;
    /* CMD_FOCUS_STOP is served above; CMD_HOME and CMD_RING_SET are rejected by malformed. */
    default:
        break;
    }
}


/* Use the ordinary command path with BSK_SEQ_BOARD so button gotos share host admission and
 * completion tracking. */
static bsk_err_t board_goto(int32_t pos)
{
    bsk_cmd_t c = {.seq = BSK_SEQ_BOARD, .op = CMD_FOCUS_GOTO, .arg = pos};
    const bsk_ack_t *a;
    bsk_session_command(&c);
    a = session_ack_last();
    return a->result == ACK_REJECTED ? a->reason : E_OK;
}

/* On release: short goes to the stored mark, long sets the mark here, 4 s or more does nothing.
 * Every release is journaled. A press whose observation was interrupted (mark.h) is reported
 * lost; one started outside READY, or released while a command is pending (motion or Custom, the
 * same exclusion as bsk_session_command), is ignored. A long press completes with its write
 * result (cmd_mark_poll); mark.c refuses it with E_BUSY during another gesture's write. Leaving
 * READY forgets the session and the press with it, so no gesture crosses sessions. */
void cmd_button(uint64_t t)
{
    bsk_btn_t b;
    uint8_t at;
    bool lost;
    bsk_mark_t m;
    bsk_err_t e;
    if (!mark_button(t, (uint8_t)session_state(), &b, &at, &lost)) return;
    if (lost) {
        bsk_journal_btn(b, BSK_BTN_IGNORE, "lost");
        return;
    }
    if (b == BSK_BTN_HELD) {
        bsk_journal_btn(b, BSK_BTN_IGNORE, NULL);
        return;
    }
    if (at != SESSION_READY) {
        bsk_journal_btn(b, BSK_BTN_IGNORE, bsk_state_name(at));
        return;
    }
    if (motion_busy() || cu.wait) {
        bsk_journal_btn(b, BSK_BTN_IGNORE, bsk_err_token(E_BUSY));
        return;
    }
    if (b == BSK_BTN_LONG) {
        e = mark_set(BSK_MARK_HERE);
        if (e == E_OK) {
            mark_fly(true, 0);
            return;
        }
    } else if (!mark_get(&m)) {
        bsk_journal_btn(b, BSK_BTN_ER, "nomark");
        return;
    } else {
        e = board_goto(m.position);
    }
    bsk_journal_btn(b, e == E_OK ? BSK_BTN_OK : BSK_BTN_ER, e == E_OK ? NULL : bsk_err_token(e));
}
