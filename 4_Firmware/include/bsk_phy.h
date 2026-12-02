/* PHY boundary for mount frames, signals, power rails, fault reports and the XDETECT interlock. */
#ifndef BSK_PHY_H
#define BSK_PHY_H

#include <stdbool.h>
#include <stdint.h>

#include "bsk_err.h"

/* PHY validates frame syntax; upper layers interpret message payloads. Wire layout: F0,
 * little-endian total length, class, sequence, messages, 16-bit checksum, 55. Accepted frames
 * have a consistent length within BSK_FRAME_MAX, class 1..3, and a valid checksum over bytes 1
 * through length - 4. Message boundaries are a protocol-layer responsibility.
 * SESSION owns power sequencing. PHY exposes VD, BODY_CS, LENS_CS, presence and rails; LENS_CS
 * changes do not delimit UART frames. The exception is the removal interlock: D2 is the last
 * contact made and first released, so PHY must cut power and driven signals without waiting for
 * SESSION.
 * On a possible removal while present, the first edge arms a 2 ms timer; further edges do not
 * restart it. The ISR callback rereads D2: still absent cuts both rails, TXD, BODY_CS and VD;
 * present reports a diagnostic bounce without changing presence. While already absent, removal
 * cuts immediately. The interlock starts closed and opens only after 300 ms of confirmed
 * insertion. While closed it rejects enabling rails, driven lines or VD; disabling them remains
 * allowed. Presence delivery is described by bsk_phy_poll. */

/* The two switched lens rails, each with its own load switch and FAULT# input. */
typedef enum {
    BSK_RAIL_LOGIC,   /* D0, EN_LOGIC. */
    BSK_RAIL_MOTOR,   /* D1, EN_MOTOR. */
} bsk_rail_t;

/* TPS2552 FAULT# inputs are active low. They produce diagnostics only: PHY does not cut power on
 * a rail fault. Each report carries the captured commanded rail state.
 * Counters retain inferred activations independently of queue losses, including an initially
 * active fault with its rail off. Sampling may reconstruct a pulse at one timestamp; it cannot
 * count arbitrarily fast physical edges exactly (fault_edge in phy_common.h). */

/* Firmware frame ceiling: the Samyang AF 135 drops a received frame whose length high byte is not
 * zero (7_Docs/E-Mount/protocol.md § 3.2). Larger input is rejected as E_FRAMING. */
#define BSK_FRAME_MAX 255u
/* F0, two length bytes, class, sequence, two checksum bytes and 55. */
#define BSK_FRAME_OVERHEAD 8u
#define BSK_MSG_MAX (BSK_FRAME_MAX - BSK_FRAME_OVERHEAD)

/* A decoded frame, as sent by bsk_phy_send or received in BSK_PHY_FRAME. */
typedef struct {
    uint8_t  cls;                 /* Class 1..3. */
    uint8_t  seq;
    uint16_t len;                 /* Payload length in message bytes. */
    uint8_t  msg[BSK_MSG_MAX];    /* Message bytes, including each type byte. */
} bsk_frame_t;

/* Rejected bytes are diagnostic input only. E_FRAMING groups discarded data; UART E_BUS flushes
 * pending junk/input without reporting it twice. A lost-edge E_BUS has no raw bytes. n counts
 * all rejected bytes; b retains only a bounded prefix. Grouping/expiry rules are defined by the
 * shared RX stream in phy_common.h. */
#define BSK_PHY_RAW_MAX 256u

/* The input discarded by one BSK_PHY_ERROR. */
typedef struct {
    uint16_t n;       /* Total discarded bytes; zero means no raw payload. */
    uint16_t len;     /* Number of leading bytes copied into b. */
    uint8_t  b[BSK_PHY_RAW_MAX];
} bsk_phy_raw_t;

/* The kinds of event bsk_phy_poll returns. */
typedef enum {
    BSK_PHY_FRAME,    /* Syntactically valid received frame. */
    BSK_PHY_ERROR,    /* E_FRAMING for discarded input, or E_BUS. */
    BSK_PHY_LENS_CS,  /* LENS_CS level change for handshaking, not UART framing. */
    BSK_PHY_VD,       /* Observed board-generated VD edge. */
    /* Confirmed presence change, retained outside the event queue; see bsk_phy_poll. */
    BSK_PHY_PRESENCE,
    /* D2 returned before removal confirmation. Diagnostic only; may be lost through queue
     * overflow. */
    BSK_PHY_BOUNCE,
    BSK_PHY_FAULT,    /* Rail fault activation/release; diagnostic event carried through queues. */
} bsk_phy_event_kind_t;

/* One event; the member of u that kind names is valid. */
typedef struct {
    bsk_phy_event_kind_t kind;
    uint64_t             t_us;    /* Event timestamp in microseconds. */
    union {
        bsk_frame_t frame;        /* BSK_PHY_FRAME payload. */
        struct {                  /* BSK_PHY_ERROR payload. */
            bsk_err_t     err;
            bsk_phy_raw_t raw;    /* Input discarded by this error. */
        };
        bool        level;        /* BSK_PHY_LENS_CS: resulting level, true for high. */
        bool        present;      /* BSK_PHY_PRESENCE: true when present, D2 grounded. */
        struct {                  /* BSK_PHY_FAULT payload. */
            bsk_rail_t rail;
            bool       active;    /* True while FAULT# is active low. */
            bool       on;        /* Commanded rail state at the event timestamp. */
        } fault;
    } u;
} bsk_phy_event_t;

/* Transmit with BODY_CS asserted around the UART write and completion wait. Return E_OK, or the
 * failure, which says what was written:
 *   - E_BUS: nothing was written, nothing left;
 *   - E_BUS_WRITTEN: the bytes were written but their completion was not seen (components/phy/phy.c):
 *     the frame may have left, and the lens may have received and answered it.
 * Precondition: f->len <= BSK_MSG_MAX. The sole caller, bench_core (sim/test/send_guard.sh), rejects
 * longer frames; PHY does not check again (no guard downstream of the barrier). */
bsk_err_t bsk_phy_send(const bsk_frame_t *f);

/* Set BODY_CS for handshaking outside a frame send; requires driven lines for an electrical
 * effect. */
void bsk_phy_body_cs(bool high);

/* Read the current LENS_CS level directly. Edge events cannot reveal a line already high at PHY
 * initialization: a Sony lens left powered before the handshake holds it high. */
bool bsk_phy_lens_cs(void);

/* Set VD frequency in hertz; zero stops it and leaves the pin high impedance with pulldown.
 * Observed edges are queued as BSK_PHY_VD and can be lost through queue overflow. The interlock
 * rejects starting VD while absent and rechecks after routing; stopping always succeeds. SESSION
 * requests only VD_HZ or zero. Board LEDC configuration failure aborts rather than silently
 * leaving VD stopped. */
bool bsk_phy_vd(uint16_t hz);

/* Return the next event, or false. Merge retained presence by timestamp with ordinary queue
 * order; other event sources are not globally sorted.
 * Presence starts absent. After insertion debounce, an attached lens is reported present.
 * Removal after delivered presence is retained despite queue overflow; undelivered insertion
 * followed by removal may cancel. Delivered presence values alternate. */
bool bsk_phy_poll(bsk_phy_event_t *ev);

/* Control the board's logic and motor rails; both start off. The XDETECT interlock rejects
 * turning a rail on while absent. The check and GPIO update share the removal ISR's critical
 * section, so cutoff cannot occur between them. Turning a rail off always succeeds. */
bool bsk_phy_rail(bsk_rail_t rail, bool on);

/* Control TXD, RXD routing and BODY_CS; VD has its own control. Released lines are high
 * impedance with pulldowns and UART routing removed. Driven lines route TXD/RXD and start
 * BODY_CS low. This prevents powered signals from feeding an unpowered lens through protection
 * diodes. SESSION releases signals before rail shutdown and enables them after power sequencing.
 * The interlock rejects enabling while absent and rechecks after routing; if removal occurred
 * during the driver calls, it restores the released state. Disabling always succeeds.
 * RX processing is enabled only within the driven-line window. Closing it discards pending
 * parser input; events already queued remain deliverable. Re-enabling an already open window
 * does not reset reception. UART noise/errors outside the window are neither published nor
 * counted. LENS_CS events and lost-edge errors remain independent of RX gating. This excludes
 * shutdown discharge noise from protocol input; rxd_rest explains the board's RXD resting level. */
bool bsk_phy_lines(bool drive);

/* Boot-lifetime diagnostics, read on the session task. evq_drop counts oldest-event discards
 * from the output queue. tx_wait_us measures the longest UART completion wait, excluding the
 * preceding write. tx_timeout counts completion timeouts and sends refused while a previous
 * timed-out transfer is still pending. fault_motor/logic count interrupt-side inferred
 * activations, independently of event delivery. */
typedef struct {
    uint32_t evq_drop;
    uint32_t tx_wait_us;
    uint32_t tx_timeout;
    uint32_t fault_motor;
    uint32_t fault_logic;
} bsk_phy_stats_t;

/* Copy the counters, on the session task. */
void bsk_phy_stats(bsk_phy_stats_t *st);

/* Call once from app_main to configure pins, UART, released signals, disabled rails and the
 * closed XDETECT interlock, then start RX processing. Initialization emits no frame. */
void bsk_phy_init(void);

/* Name of the task bsk_phy_init creates, by which DEBUG finds it (components/host/host_usb.c); a
 * macro, so the simulated PHY has nothing to implement. */
#define BSK_PHY_TASK "phy"

#endif
