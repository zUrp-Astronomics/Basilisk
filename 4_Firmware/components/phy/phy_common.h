/* The PHY logic common to the board (phy.c) and the simulated PHY (sim/phy_sim.c): frame codec,
 * streaming RX, XDETECT interlock and rail-fault observations. Pure C, no ESP-IDF call; the inline
 * helpers run in ISR context on the board. Frame format: 7_Docs/E-Mount/protocol.md § 3. */
#ifndef PHY_COMMON_H
#define PHY_COMMON_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "bsk_phy.h"

/* Frame checksum: the 16-bit sum of bytes 1 to len - 4 (length, class, sequence and message), for
 * a frame of len bytes laid out as in protocol.md § 3.1. */
uint16_t fr_sum(const uint8_t *frame, size_t len);

/* Encode one complete frame into out; return its byte count, n + BSK_FRAME_OVERHEAD. Unchecked
 * preconditions: n <= BSK_MSG_MAX, and out holds that byte count. A message reaches the encoder
 * already bounded: by bench_core on the way to the lens, by fr_decode on reception, by the
 * bsk_txn.h preconditions on a refused frame. */
size_t fr_encode(uint8_t cls, uint8_t seq, const uint8_t *msg, size_t n, uint8_t *out);

/* Decode exactly n bytes, not a prefix. Return E_OK and populate f only for a complete frame
 * with valid size, class, checksum and delimiters; otherwise E_FRAMING. */
bsk_err_t fr_decode(const uint8_t *b, size_t n, bsk_frame_t *f);

/* Requires n >= 1. FR_OK fills f and *len for a valid frame at b[0]; FR_SHORT retains a
 * plausible incomplete header/frame; FR_BAD rejects this starting byte. Callers must not discard
 * FR_SHORT until it expires. */
typedef enum { FR_OK, FR_SHORT, FR_BAD } fr_scan_t;

/* Judge the n bytes at b as the start of a frame; the result as described for fr_scan_t. */
fr_scan_t fr_scan(const uint8_t *b, size_t n, bsk_frame_t *f, size_t *len);

/* Describe n contiguous rejected bytes (n <= 65535); n == 0 means no bytes accompany the error.
 * Only the bounded prefix is retained. */
void phy_raw(bsk_phy_raw_t *r, const uint8_t *b, size_t n);

/* Frame boundaries follow encoded length, not LENS_CS: the FE 24-105 G can lower CS before UART
 * delivers its last byte, and judging at that edge truncates its 0x01 reply.
 * Retain incomplete candidates until more input or expiry. Rejected bytes are counted and kept
 * only as a diagnostic prefix, never rescanned. Report junk before the next frame, after
 * RX_STALE_US silence, or at RX_CAP discarded bytes. Event timestamps are judgement times. */
#define RX_STALE_US 20000u
#define RX_CAP      4096u

/* The streaming receiver of one UART: its undecided bytes and its pending junk report. */
typedef struct {
    uint8_t       b[RX_CAP];
    /* Undecided bytes, including an incomplete candidate and any following input. */
    size_t        n;
    /* Discarded bytes awaiting an error report: total count and bounded prefix. */
    bsk_phy_raw_t junk;
    uint64_t      last;    /* Timestamp of the most recently received byte. */
} rx_t;                    /* Zero initialization represents an empty stream. */

/* Commit k bytes already written at r->b + r->n, at time t. Caller must keep k <= RX_CAP - r->n;
 * draining rx_next until false guarantees free space. */
void rx_got(rx_t *r, size_t k, uint64_t t);

/* Return the next frame or E_FRAMING report, timestamped now. Call until false; false may mean
 * empty, an incomplete candidate, or junk still awaiting its reporting boundary. */
bool rx_next(rx_t *r, uint64_t now, bsk_phy_event_t *e);

/* Earliest expiry judgement time, or UINT64_MAX when nothing is pending. Expiry requires
 * strictly more than RX_STALE_US of silence. */
uint64_t rx_deadline(const rx_t *r);

/* Flush into an E_BUS report: already discarded but unreported bytes first, then undecided
 * input. No byte may be reported both here and in E_FRAMING. */
void rx_flush(rx_t *r, bsk_phy_raw_t *raw);

/* Silently invalidate the entire receive window. Neither pending junk nor partial frames may
 * leak into the next window. */
void rx_clear(rx_t *r);

/* XDETECT connects last and disconnects first. Insertion needs sampled stability; removal uses a
 * real-time timer started by its first edge, without restarting on chatter. The interlock stays
 * open during that debounce.
 * Retain presence changes outside the event queue so overflow cannot erase removal. An
 * undelivered insertion cancels with its following removal; otherwise removal precedes
 * reinsertion. Removal timestamps record the cut decision, not the first edge.
 * Board callers serialize state under pres_mux. Inline ISR helpers must stay callable with flash
 * cache disabled. Debounce constants do not bound event delivery latency. */
#define D2_DEBOUNCE_US (300u * 1000u)   /* Sampled insertion stability before presence. */
#define D2_DROP_US     2000u      /* Removal debounce interval in real time. */

/* The XDETECT presence and interlock state; on the board, shared by the ISR and the PHY task. */
typedef struct {
    bool     present;   /* Confirmed presence also opens the interlock. */
    bool     raw;       /* Last sampled insertion level since the most recent removal. */
    uint64_t since;     /* Start of the current sampled level. */
    bool     drop, ins; /* Retained removal and confirmed insertion awaiting delivery. */
    uint64_t drop_t, ins_t; /* Their event timestamps. */
    bool     pend;      /* Removal debounce pending since pend_t. */
    uint64_t pend_t;    /* First edge of the pending removal debounce. */
/* Zero initialization: absent, interlock closed, no pending event or debounce. */
} pres_t;

/* Confirm a removal at t: close the interlock and retain the removal for delivery, or cancel an
 * insertion not yet delivered. Callers on the board hold pres_mux. */
static inline __attribute__((always_inline)) void pres_drop(pres_t *p, uint64_t t)
{
    if (p->present && p->ins) {
        p->ins = false;
    } else if (p->present) {
        p->drop = true;
        p->drop_t = t;
    }
    p->present = false;
    p->raw = false;
}

/* What pres_edge asks of its caller. */
typedef enum {
    PRES_CUT,    /* Already absent: state updated; caller must cut now. */
    PRES_ARM,    /* First edge while present: caller must arm D2_DROP_US. */
    PRES_WAIT,   /* Debounce already pending; do not restart its timer. */
} pres_edge_t;

/* Take an XDETECT absence edge at t (from the ISR on the board, under pres_mux); the result says
 * what the caller must do. */
static inline __attribute__((always_inline)) pres_edge_t pres_edge(pres_t *p, uint64_t t)
{
    if (!p->present) {
        pres_drop(p, t);
        return PRES_CUT;
    }
    if (p->pend) return PRES_WAIT;
    p->pend = true;
    p->pend_t = t;
    return PRES_ARM;
}

/* Resolve the removal debounce from the freshly sampled absent level. Clear pending state; true
 * requires the caller to cut, false leaves confirmed presence unchanged. */
static inline __attribute__((always_inline)) bool pres_expire(pres_t *p, bool absent, uint64_t t)
{
    p->pend = false;
    if (absent) pres_drop(p, t);
    return absent;
}

/* Sample insertion level at t; true means newly confirmed presence. Absence sampling only resets
 * insertion debounce: removal belongs to pres_edge/pres_expire. */
bool pres_sample(pres_t *p, bool present, uint64_t t);

/* Pending insertion deadline, or UINT64_MAX if none. */
uint64_t pres_deadline(const pres_t *p);

/* Consume the oldest retained presence change at or before `before` into e. Use UINT64_MAX when
 * no queued event limits it. False leaves e unchanged. */
bool pres_next(pres_t *p, uint64_t before, bsk_phy_event_t *e);

/* FAULT# is not latched. Edge evidence plus sampled-level parity gives a minimum count: equal
 * inactive levels imply a pulse, equal active levels imply OFF then ON. More edges between
 * observations collapse to that minimum.
 * Count before queueing so lost reports do not erase activations. Board ISR callers serialize
 * fault_edge with rail-state capture under pres_mux; fault_events expands observations outside
 * the ISR. */
typedef struct {
    bool     active;    /* Last observed level: true means FAULT# is low. */
    uint32_t n;         /* Counted activations since startup. */
} fault_t;              /* Zero initialization: inactive, no counted activation. */

/* The observation fault_edge derives from one settled FAULT# level. */
typedef enum {
    FAULT_ON,
    FAULT_OFF,
    FAULT_PULSE,        /* Activation followed by deactivation before sampling. */
    FAULT_REON,         /* Deactivation followed by reactivation before sampling. */
} fault_ev_t;

/* Requires evidence of an edge, or initial sampling of an active fault; active is the settled
 * active-low level. */
static inline __attribute__((always_inline)) fault_ev_t fault_edge(fault_t *f, bool active)
{
    bool was = f->active;
    f->active = active;
    if (was && !active) return FAULT_OFF;
    f->n++;
    if (was) return FAULT_REON;
    return active ? FAULT_ON : FAULT_PULSE;
}

/* ESP-IDF clears the triggering edge before invoking the callback. Consume any new edge status
 * after reading the level, then resample until no new status remains. Otherwise an edge already
 * seen in the level can invoke a second callback and create a phantom pulse.
 * again() must clear a set status before returning true. The returned level lies between the
 * final clear and an unchanged status read. The loop has no software iteration limit and relies
 * on the physical fault signal settling; rail is passed unchanged to both accessors. */
static inline __attribute__((always_inline)) bool fault_settle(bool (*level)(bsk_rail_t), bool (*again)(bsk_rail_t),
                                                               bsk_rail_t rail)
{
    bool active;
    do active = level(rail);
    while (again(rail));
    return active;
}

/* Expand an observation into one or two same-timestamp BSK_PHY_FAULT events. Caller provides
 * space for two; used by startup/task handling and the simulator. */
uint8_t fault_events(fault_ev_t k, bsk_rail_t rail, bool on, uint64_t t, bsk_phy_event_t e[2]);

#endif
