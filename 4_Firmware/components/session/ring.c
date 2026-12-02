/* The lens ring (ring.h). Invariant: the 0x04 body-AF bit is set exactly when role ==
 * RING_APERTURE; role() and ring_forget update both together. */
#include "ring.h"

#include <stdlib.h>
#include <string.h>

#include "bsk_journal.h"
#include "bsk_session.h"
#include "bsk_txn.h"
#include "lens_rx.h"

#define BODY_AF_OFF 3u        /* 0x04 data offset, excluding type. */
/* Body AF-mode bit releases lens focus control; independent of the 0x03 AF hold bit. */
#define BODY_AF_BIT 0x02u
#define SW_MF       0x02u     /* 0x05 offset 62 bit 1 selects MF. */
#define PULSES      2         /* Signed offset-60 units per third-stop. */
#define PAUSE_US    400000u   /* Silence interval ending a gesture. */
#define PUB_US      1000000u  /* Suppress pulse input after a reported aperture change. */
#define CAP_PER_S   3u        /* Maximum pulse-driven third-stops per second. */
#define GESTURE_N   4096u     /* Bound gesture accumulators under a continuous nonzero stream. */

/* Third-stop scale (f/1.0 to f/45) in lens codes 256(Av+16): the code column of SESSION's shared
 * scale (BSK_APERTURE_THIRDS, bsk_session.h). Search in code space to keep floating point out of
 * SESSION. */
#define CODE(code, fnum) code,
static const uint16_t THIRDS[] = {BSK_APERTURE_THIRDS(CODE)};
#undef CODE
#define N_THIRDS (sizeof THIRDS / sizeof THIRDS[0])

_Static_assert(BODY_AF_OFF < BSK_TXN_LOOP04_LEN - 1, "the bit is in the 0x04");

static struct {
    bsk_ring_t role;
    /* First-value/change suppression for the optional offsets logged by watch(). */
    bool       said[3];
    uint8_t    last[3];

    int32_t    accum;         /* Same-direction pulse remainder below one third-stop. */
    int32_t    gesture;
    uint32_t   thirds;        /* Third-stops that actually changed the target. */
    uint32_t   frames;
    uint32_t   capped;
    /* Timestamp of the last rate-admitted step attempt; preserved across gestures, role changes
     * and sessions. */
    uint64_t   third_us;
    uint64_t   last_us;
    uint16_t   pub_code;
    bool       pub;
    uint64_t   pub_us;
    /* Offset 60 returned to zero after the last period with turn disabled. */
    bool       quiet;
} r;

static void gesture_forget(void)
{
    r.accum = 0;
    r.gesture = 0;
    r.thirds = 0;
    r.frames = 0;
    r.capped = 0;
    r.pub_code = 0;
    r.pub = false;
}

static void role(bsk_ring_t v)
{
    if (v == r.role) return;
    r.role = v;
    gesture_forget();
    bsk_txn_loop04(BODY_AF_OFF, BODY_AF_BIT, v == RING_APERTURE ? BODY_AF_BIT : 0);
    bsk_journal_ring(v == RING_APERTURE);
}

/* Use the nearest conventional third-stop as the starting point. Count only changes surviving
 * the shared aperture clamp. */
static bool step(int dir)
{
    int cur = session_aperture_target();
    size_t best = 0;
    for (size_t i = 1; i < N_THIRDS; i++)
        if (abs(THIRDS[i] - cur) < abs(THIRDS[best] - cur)) best = i;
    if (dir > 0 && best + 1 < N_THIRDS) best++;
    if (dir < 0 && best > 0) best--;
    session_aperture(THIRDS[best]);
    return session_aperture_target() != cur;
}

/* Finish only the summary counters; callers decide whether to discard the pulse remainder. The
 * hard gesture bound preserves that remainder. */
static void gesture_end(void)
{
    bsk_journal_gesture(r.gesture, r.thirds, r.frames, r.capped);
    r.gesture = 0;
    r.thirds = 0;
    r.frames = 0;
    r.capped = 0;
}

/* Offset 60 is a signed pulse count on some lenses, not merely +/-1. Discard rate-capped steps
 * instead of deferring them, so aperture stops when the ring stops.
 * Bound summary counters under continuous input without losing the pulse remainder or rate
 * history. Reversal/pause still discard the remainder even after a summary boundary.
 * A Samyang can publish a changed aperture and ring pulses for the same gesture
 * (7_Docs/E-Mount/samyang.md § 5.5). A changed reported aperture therefore suppresses pulses for
 * PUB_US to avoid double-counting; its first value only establishes a baseline. */
static void aperture(const lens_rx_t *l, uint64_t t)
{
    if (l->ap_ring && r.pub_code && l->ap_ring != r.pub_code) {
        r.pub = true;
        r.pub_us = t;
        session_aperture(l->ap_ring);
    }
    if (l->ap_ring) r.pub_code = l->ap_ring;
    if (r.pub && t - r.pub_us > PUB_US) r.pub = false;
    if (r.pub) return;
    if (l->move) {
        int32_t d = (int8_t)l->move;
        if (r.accum && (r.accum > 0) != (d > 0)) r.accum = 0;
        if (r.gesture && (r.gesture > 0) != (d > 0)) gesture_end();
        r.accum += d;
        r.gesture += d;
        r.frames++;
        r.last_us = t;
        while (abs(r.accum) >= PULSES) {
            if ((t - r.third_us) * CAP_PER_S >= 1000000u) {
                r.third_us = t;
                r.thirds += step(r.accum);
            } else {
                r.capped++;
            }
            r.accum -= r.accum > 0 ? PULSES : -PULSES;
        }
        if (r.frames == GESTURE_N) gesture_end();
    } else if (t - r.last_us > PAUSE_US) {
        if (r.gesture) gesture_end();
        r.accum = 0;
    }
}

static void watch(unsigned i, bool have, uint8_t off, uint8_t v)
{
    if (!have || (r.said[i] && r.last[i] == v)) return;
    r.said[i] = true;
    r.last[i] = v;
    bsk_journal_lens(off, v);
}

void ring_init(void) { memset(&r, 0, sizeof r); }

void ring_forget(void)
{
    /* The next known role transition clears gesture state; preserve cross-session rate timing. */
    r.role = RING_UNKNOWN;
    bsk_txn_loop04(BODY_AF_OFF, BODY_AF_BIT, 0);
    memset(r.said, 0, sizeof r.said);
}

void ring_frame(uint8_t type, uint64_t t, bool turn)
{
    const lens_rx_t *l = lens_rx();
    /* Do not interpret 0x06 velocity-history bytes as ring input: Sony AF activity makes them
     * nonzero, which would step the aperture unintentionally. Ring input comes only from 0x05
     * (7_Docs/PROTOCOL.md § 2; weiziqian's E-mount-protocol-RE). */
    if (type != 0x05) return;
    watch(0, l->have62, 62, l->o62);
    watch(1, l->have64, 64, l->o64);
    watch(2, l->have66, 66, l->o66);
    if (l->have62) role(l->o62 & SW_MF ? RING_FOCUS : RING_APERTURE);
    if (!turn) r.quiet = false;
    else if (!l->move) r.quiet = true;
    if (r.role == RING_APERTURE && r.quiet) aperture(l, t);
}

bsk_ring_t ring_role(void) { return r.role; }
