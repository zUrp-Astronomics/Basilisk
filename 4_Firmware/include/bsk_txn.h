/* TRANSACTION: the frames SESSION exchanges with the lens. The VD-paced 0x03/0x04 pair loop, one
 * class-2 request awaiting its reply, and class-1 sends held behind the pair's 0x04. */
#ifndef BSK_TXN_H
#define BSK_TXN_H

#include <stdbool.h>
#include <stdint.h>

#include "bsk_bench_core.h"
#include "bsk_err.h"
#include "bsk_flow.h"
#include "bsk_phy.h"

/* SESSION owns this single-task API. Every frame passes through bench_core; retries belong to
 * SESSION.
 * VD schedules a 0x03/0x04 pair with one sequence. Call tick at each event timestamp before
 * delivering that event: a later VD must not replace an unserviced pair. Other sends wait for
 * the 0x04 slot, including when that frame is skipped.
 * Requests correlate by message type and, for 0x40/0x0B/0x0A, distinguishing payload (answers in
 * txn.c). Identical requests cannot be separated from late replies; callers must prevent unsafe
 * reuse, as Custom does. Receive errors do not complete a request. After E_BUS_WRITTEN the
 * request may have left and its reply may still arrive with no requester (bsk_phy.h); SESSION
 * must not re-ask either (cmd.c). */

/* State of the single class-2 request. */
typedef enum {
    TXN_IDLE,
    TXN_WAIT,    /* Waiting for queued transmission or a reply; deadline starts when released. */
    TXN_DONE,    /* Reply available through bsk_txn_reply. */
    TXN_FAILED,  /* Failure reason available through bsk_txn_error. */
} bsk_txn_state_t;

/* Declare the lens classification passed to bench_core with every frame. */
void bsk_txn_samyang(bsk_bench_lens_t lens);

/* Lengths and offsets passed to the builders below (bsk_txn_request, bsk_txn_send: len <=
 * BSK_MSG_MAX; bsk_txn_loop03, bsk_txn_loop04, bsk_txn_attach: the bound stated for each) are
 * unchecked preconditions: the copy happens before bench_core, which judges authorization, not
 * buffer bounds. Every caller passes constants and checks them at compile time (_Static_assert next
 * to its message or offset). */

/* Replace the previous request with a copied class-2 payload; the caller must first consume or
 * abandon the old result. timeout_ms starts on emission/release, not queue admission. Return
 * WAIT or FAILED. Between pair frames, queue behind 0x04; a full queue gives E_BUSY, and loop
 * shutdown aborts a held request with E_ABORTED. A send failure gives E_FORBIDDEN, E_BUS or
 * E_BUS_WRITTEN. Sequence numbering continues across sessions. */
bsk_txn_state_t bsk_txn_request(const uint8_t *msg, uint16_t len, uint32_t timeout_ms, uint64_t now_us);

/* Capacity of the queue of sends held behind the pair's 0x04. */
#define BSK_TXN_HELD_MAX 4u

/* Send a class-1 message without changing the active request. E_OK means sent successfully or
 * accepted into the held queue; use bsk_txn_held_place/end to distinguish them. A full queue
 * gives E_BUSY; an immediate send can return E_FORBIDDEN, E_BUS or E_BUS_WRITTEN. Sequence
 * advances only on successful transmission. */
bsk_err_t bsk_txn_send(const uint8_t *msg, uint16_t len);

/* Slot of the last queued bsk_txn_send, or BSK_TXN_SENT if it was not queued, including
 * immediate failure or full-queue refusal. */
#define BSK_TXN_SENT 0xFFu
uint8_t bsk_txn_held_place(void);

/* Query a held slot; place < BSK_TXN_HELD_MAX is an unchecked precondition (out of range reads
 * past the array). False while pending; otherwise write its send result or E_ABORTED if loop
 * shutdown prevented emission. The result survives only until that slot is reused. Read after
 * tick or loop(false), before submitting another send. */
bool bsk_txn_held_end(uint8_t place, bsk_err_t *e);

/* Enable/disable the pair loop. Disabling cancels pending pair frames and aborts held sends
 * without notifying the pair observer. Payload fields and attachment remain owned by the upper
 * layer and must be cleared when forgetting the session. */
void bsk_txn_loop(bool on);
bool bsk_txn_loop_on(void);                 /* Whether the pair loop is enabled. */

/* Includes the 0x03 type byte. */
#define BSK_TXN_LOOP03_LEN 21u
/* Includes the 0x04 type byte. */
#define BSK_TXN_LOOP04_LEN BSK_FLOW_LEN04
/* Largest attachment: what the frame holds after the 0x04. */
#define BSK_TXN_ATTACH_MAX (BSK_MSG_MAX - BSK_TXN_LOOP04_LEN)

/* Update selected bits in 0x03; off excludes the type byte and must be below BSK_TXN_LOOP03_LEN
 * - 1. Unmasked bits remain unchanged; the value persists across pairs. */
void bsk_txn_loop03(uint8_t off, uint8_t mask, uint8_t bits);

/* Equivalent update for 0x04; off excludes the type byte and must be below BSK_TXN_LOOP04_LEN -
 * 1. */
void bsk_txn_loop04(uint8_t off, uint8_t mask, uint8_t bits);

/* Copy an attachment of at most BSK_TXN_ATTACH_MAX bytes after the next eligible 0x04, using the
 * pair's sequence. If sends are already queued behind that 0x04, defer the attachment to the
 * following pair so it cannot overtake them. Replace any previous attachment; zero length clears
 * it and allows NULL.
 * Consume only on successful carrying-frame transmission. Skipped or failed attempts retain it,
 * even when E_BUS_WRITTEN may mean partial or complete emission; attachments must tolerate
 * duplicate delivery, as absolute-position 0x1D does. */
void bsk_txn_attach(const uint8_t *msg, uint16_t len);

/* True after a failed attempt carrying the attachment, even after later success; reset by
 * attach(). Any failure counts, since E_BUS_WRITTEN may follow emission. A skipped frame does not
 * set it. MOTION uses this to distrust acknowledgements after possible duplicate delivery. */
bool bsk_txn_attach_failed(void);

/* Notify one observer after both pair frames succeed and held sends have been released, before
 * the next VD event. No callback for an incomplete pair. The callback may update fields, attach
 * a message or send; NULL removes it. */
typedef void (*bsk_txn_pair_fn)(void);
void bsk_txn_loop_observer(bsk_txn_pair_fn fn);

/* Due 0x03 slots, including skipped/failed sends, modulo 2^32. Compare at submission and in the
 * pair callback to tell whether that pair began before submission; drive uses this for its AF
 * hold. */
uint32_t bsk_txn_n03(void);

/* Deliver events in conjunction with tick as described above. */
void bsk_txn_on_event(const bsk_phy_event_t *e);

/* Service pair frames due through now_us, then expire an emitted WAIT request whose deadline has
 * been reached. Held requests do not time out before release. */
void bsk_txn_tick(uint64_t now_us);
uint64_t bsk_txn_deadline(void);            /* UINT64_MAX unless an emitted request is WAIT. */
uint64_t bsk_txn_next(void);                /* Earliest request or pair-frame deadline. */

/* Pairs discarded because they were too late: bsk_txn_real sets the real step-entry time before
 * ticking historical deadlines, otherwise lateness is invisible; its initial zero reference
 * rejects no late pair. bsk_txn_late returns the discarded-pair count and the maximum lateness in
 * microseconds since bsk_txn_late_clear, which SESSION calls at initialization. */
typedef struct {
    uint32_t n;
    uint32_t max_us;
} bsk_txn_late_t;
void bsk_txn_real(uint64_t now_us);
bsk_txn_late_t bsk_txn_late(void);
void bsk_txn_late_clear(void);

bsk_txn_state_t bsk_txn_state(void);        /* State of the current request. */
bsk_err_t bsk_txn_error(void);              /* Valid in FAILED. */
/* Valid in DONE, and still readable after bsk_txn_ack until the frame answering the next request
 * overwrites it. SESSION relies on this: it reads the cause, acknowledges, then passes the reply to
 * init, which submits the next request (session.c, advance); acknowledging afterwards would return
 * that new request to IDLE. */
const bsk_frame_t *bsk_txn_reply(void);
void bsk_txn_ack(void);                     /* Return to IDLE after consuming DONE or FAILED. */

#endif
