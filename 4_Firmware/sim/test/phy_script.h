/* The scripted PHY: a minimal lens responder behind bsk_phy.h, without the XDETECT lock, linked in place of
 * sim/phy_sim.c into test_session_script and the fuzz programs that drive the session (sim/test/programs.sh).
 *
 * It plays a lens reduced to what the script gives it, on a virtual clock in µs:
 *   - to each class 2 request whose type has a reply, it returns that message (class 2), after
 *     its delay; without a reply, it stays silent;
 *   - with `flow`, after each 0x04 received, it emits a 0x05 then a 0x06 (class 1); `flow_on_0a`
 *     turns `flow` on when it replies to the 0x0A;
 *   - with `handshake`, it raises LENS_CS 1.1 ms after BODY_CS high, and lowers it 1.1 ms after BODY_CS
 *     low ("more than 1 ms", protocol.md § 2); then the handshake is done. A LENS_CS already high
 *     (ps_lens_cs_start) is not raised again, and falls only at a BODY_CS low that follows a BODY_CS
 *     high;
 *   - with `mute_cs_high`, it replies to nothing it receives until its handshake LENS_CS has
 *     fallen;
 *   - the VD: one BSK_PHY_VD per requested period;
 *   - LENS_CS as read (bsk_phy_lens_cs): the level of the last BSK_PHY_LENS_CS delivered by bsk_phy_poll, or
 *     that of ps_lens_cs_start (`seen`) before the first;
 *   - with `on_send`, the test sees each received frame before the responder serves it:
 *     it can change m05 and m06 there (a moving position, the motion byte, a 1D ack after the
 *     0x06), which the flow then emits; with `fail_sends`, the next transmissions fail (E_BUS); with
 *     `written_sends`, they go out and are served like any transmission, then return E_BUS_WRITTEN (the wait for
 *     their completion timed out after the write, components/phy/phy.c).
 * The messages returned are those the test gives it: the test cites their source. It records everything
 * the board does on the wire (frames, BODY_CS, rails, VD, lines driven or released), timestamped. Releasing the
 * lines sets BODY_CS low for the lens (the board's pull-down). D2, PHY errors and rail FAULTs are injected
 * as PHY reports them (presence already filtered by the debounce, E_FRAMING, E_BUS). It does not have the XDETECT
 * lock: bsk_phy_rail, bsk_phy_lines and bsk_phy_vd are recorded and return true; the lock is played
 * in the simulated PHY (sim/phy_sim.c, run by test_phy and test_session135). */
#ifndef PHY_SCRIPT_H
#define PHY_SCRIPT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "bsk_phy.h"

typedef struct {
    uint8_t  msg[BSK_MSG_MAX];
    uint16_t len;          /* 0: no reply to this type */
    uint64_t delay_us;
} ps_reply_t;

typedef struct {
    ps_reply_t reply[256]; /* per request type */
    uint8_t    skip[256];  /* that many requests of this type left unanswered before replying */
    bool       handshake;
    bool       mute_cs_high;  /* nothing is served while its handshake LENS_CS is high */
    bool       flow;
    bool       flow_on_0a;
    uint8_t    m05[BSK_MSG_MAX], m06[BSK_MSG_MAX];
    uint16_t   n05, n06;
    void     (*on_send)(const bsk_frame_t *f, uint64_t t);
    uint8_t    fail_sends; /* that many next transmissions return E_BUS without sending anything */
    uint8_t    written_sends;   /* that many next transmissions go out, then return E_BUS_WRITTEN */
} ps_lens_t;

typedef enum { PS_SEND, PS_BODY_CS, PS_RAIL, PS_VD, PS_LINES } ps_act_kind_t;

typedef struct {
    ps_act_kind_t kind;
    uint64_t      t;
    bsk_frame_t   frame;   /* PS_SEND */
    bool          on;      /* PS_BODY_CS, PS_RAIL, PS_LINES (true: driven) */
    bsk_rail_t    rail;    /* PS_RAIL */
    uint16_t      hz;      /* PS_VD */
} ps_act_t;

#define PS_LOG_CAP 8192u

extern ps_lens_t g_ps;
extern ps_act_t  g_ps_log[PS_LOG_CAP];
extern size_t    g_ps_n;

void     ps_init(uint64_t t0);             /* silent lens, no handshake, clock at t0, empty journal */
void     ps_answer(uint8_t type, const uint8_t *msg, size_t len, uint64_t delay_us);
uint64_t ps_now(void);
uint64_t ps_next(void);                    /* next event, UINT64_MAX if there is none */
void     ps_run(uint64_t t);               /* the clock advances up to t */
void     ps_presence(bool present);        /* BSK_PHY_PRESENCE, at the current time */

/* A backdated event, as the board's PHY can return one (a frame dated when it is processed, queued before an edge
 * dated earlier, at its interrupt): placed at the back of the queue, unsorted, it is returned after everything in it,
 * even if dated later. The rest of the queue is then unsorted: play it on an empty queue, with no other transmission
 * before it is read. */
void     ps_push_back(const bsk_phy_event_t *e);
void     ps_error(bsk_err_t err);          /* BSK_PHY_ERROR, at the current time */
/* BSK_PHY_FAULT, at the current time, as the PHY returns it: the FAULT of `rail` activated (`active`) or cleared, the
 * rail commanded on or not at that time, from the last recorded command (bsk_phy_rail). An activation is counted
 * (fault_motor, fault_logic of bsk_phy_stats). */
void     ps_rail_fault(bsk_rail_t rail, bool active);
void     ps_frame(uint8_t cls, const uint8_t *msg, size_t len, uint64_t at);   /* a frame from the lens */
void     ps_lens_cs(bool high, uint64_t at);                                   /* LENS_CS, outside the handshake */
/* LENS_CS at this level from now on, without an event, as phy.c finds it at bsk_phy_init without publishing
 * anything; high, it is the lens's handshake LENS_CS, raised before the board starts.
 * `seen`: bsk_phy_lens_cs returns this level; without `seen`, LENS_CS is known only by its edges
 * (BSK_PHY_LENS_CS): bsk_phy_lens_cs returns it low until the first one. */
void     ps_lens_cs_start(bool high, bool seen);

#endif
