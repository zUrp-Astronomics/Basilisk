/* Observational journal controlled by LOG ON, LOG ALL and LOG OFF; disabled at boot. Lines
 * follow PROTOCOL.md § 3, with millisecond timestamps and no terminator here. RX entries
 * contain accepted frames or rejected input; TX entries record successful sends, not every byte
 * that may have reached the wire.
 * Rate limiting and the ring buffer may drop lines; dropped counts these losses. Nothing here
 * blocks. All functions run on the session task (HOST serves its USB lines there, LOG and
 * CAPTURE included), except: bsk_journal_take, by the single consumer task that drains the
 * ring; bsk_journal_gen and bsk_journal_lost, by USB writers; and reading the recording
 * (bsk_journal_capture, bsk_journal_capture_data), see below. See journal.c for rate-limit
 * exemptions and buffer capacity. */
#ifndef BSK_JOURNAL_H
#define BSK_JOURNAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "bsk_err.h"
#include "bsk_mark.h"
#include "bsk_phy.h"

/* Microsecond clock for observations without an event timestamp, such as TX and transitions;
 * NULL yields zero. The board supplies esp_timer_get_time. */
void bsk_journal_init(uint64_t (*clock_us)(void));

/* LOG ON selects nonperiodic traffic; LOG ALL includes periodic traffic. LOG OFF advances the
 * generation to invalidate pending old lines. */
void bsk_journal_set(bool on, bool all);
bool bsk_journal_on(void);    /* LOG ON or LOG ALL is in force. */
bool bsk_journal_all(void);   /* LOG ALL is in force. */

/* A received frame at its event time, a sent frame at the clock's time. No effect while disabled.
 * LOG ON hides routine 0x02/0x05 traffic, 0x06 without an appended acknowledgement, 0x03, and
 * 0x04 without a 0x1D target. Errors remain visible. The err= token distinguishes rejected input
 * from a valid frame for the bench-page parser. */
void bsk_journal_rx(const bsk_frame_t *f, uint64_t t_us);
void bsk_journal_tx(const bsk_frame_t *f);
/* Rejected PHY bytes; zero length means no byte payload. */
void bsk_journal_error(bsk_err_t e, const bsk_phy_raw_t *raw, uint64_t t_us);
/* SESSION state transition; last_error is written only for SESSION_FAULT. Transition lines have
 * their own quota, apart from traffic. */
void bsk_journal_session(uint8_t state, bsk_err_t last_error);

/* Log a gate refusal at the point it occurs, including queued sends. The frame is encoded as it
 * would have been sent, but nothing was transmitted; the entry complements bench_core's refusal
 * counter. */
void bsk_journal_refused(const bsk_frame_t *f);

/* Handshake result; up_us is the observed LENS_CS rise latency after BODY_CS, zero if already
 * high and unused for BSK_HS_NEVER_HIGH. */
typedef enum { BSK_HS_OK, BSK_HS_NEVER_HIGH, BSK_HS_STUCK_HIGH } bsk_hs_t;
void bsk_journal_handshake(bsk_hs_t r, uint64_t up_us);
/* MOTION state transition, under the transition quota. */
void bsk_journal_motion(uint8_t state);
/* A watched byte of the 0x05 at offset off took the value v. */
void bsk_journal_lens(uint8_t off, uint8_t v);
/* The ring changed role: aperture, or focus. */
void bsk_journal_ring(bool aperture);
/* Summary of a ring gesture: its pulses, the thirds applied, the frames that carried pulses and
 * the steps the rate cap discarded. Exempt from the traffic quota, so LOG ALL cannot hide it. */
void bsk_journal_gesture(int32_t pulses, uint32_t thirds, uint32_t frames, uint32_t capped);
/* Initialization 0x08 sent, once per initialization. */
void bsk_journal_body08(uint8_t flags, bool samyang);

/* Barrel-button release; why is NULL or the why= token. */
typedef enum { BSK_BTN_SHORT, BSK_BTN_LONG, BSK_BTN_HELD } bsk_btn_t;
typedef enum { BSK_BTN_OK, BSK_BTN_ER, BSK_BTN_IGNORE } bsk_btn_result_t;
void bsk_journal_btn(bsk_btn_t press, bsk_btn_result_t r, const char *why);

/* Mark operation for key: m is the stored mark for set, NULL for clear or failure. Log user
 * actions and their failures, plus failed reads; successful reloads and missing keys are silent. */
typedef enum { BSK_MARK_SET, BSK_MARK_CLEAR, BSK_MARK_STORE_ER, BSK_MARK_LOAD_ER } bsk_mark_ev_t;
void bsk_journal_mark(bsk_mark_ev_t ev, const char *key, const bsk_mark_t *m);

/* Restore entry (via < 0 means direct), skipped startup restore, or restore exit. why supplies
 * skip=/end=. The target is a mark, or a recovery position when last is true. */
void bsk_journal_restore(const bsk_mark_t *m, bool last, int32_t x, int32_t via);
void bsk_journal_restore_skip(const char *why, bool last, const bsk_mark_t *m);
void bsk_journal_restore_end(const char *why);

/* PHY presence change; removal is timestamped at the cutoff decision. */
void bsk_journal_xdetect(bool present, uint64_t t_us);

/* XDETECT bounce for diagnostics; presence did not change. */
void bsk_journal_xdetect_bounce(uint64_t t_us);

/* Rail fault transition with the commanded rail state at the event timestamp. */
void bsk_journal_rail_fault(bsk_rail_t rail, bool active, bool on, uint64_t t_us);

/* Board sensor became valid (why == NULL) or invalid (nack, crc, bus or stale), timestamped when
 * observed by the caller. */
void bsk_journal_sht40(const char *why);

/* Retry number n for message type and reason why, or its eventual abandonment. */
void bsk_journal_resend(uint8_t type, uint8_t n, bsk_err_t why);
void bsk_journal_giveup(uint8_t type, bsk_err_t why);

/* No journal line exceeds BSK_JOURNAL_LINE - 1 bytes (journal.c: the vline buffer, PRE_FITS,
 * the diff_line bound), so a buf of BSK_JOURNAL_LINE bytes holds any whole line. */
#define BSK_JOURNAL_LINE 320u

/* Single consumer: copy the next unterminated line and its generation; return zero if empty.
 * Recheck the generation under the same USB output lock used by LOG OFF replies, so stale lines
 * cannot appear after its ok. Count failed writes with bsk_journal_lost. In LOG ALL, take emits
 * a generation-tagged lost summary before the next queued line. */
size_t   bsk_journal_take(char *buf, size_t cap, uint32_t *gen);
uint32_t bsk_journal_gen(void);    /* Current generation, read by USB writers. */
void     bsk_journal_lost(void);   /* Count one line a USB writer failed to write. */

/* RAM recording (PROTOCOL.md § 3, CAPTURE): the lines LOG ALL would write for the same
 * activity, same format, without the rate limit, the ring or USB, in a RAM buffer the board
 * supplies once (bsk_journal_capture_init, before any other recording function; size 0 makes a
 * recording full from its first line). Recording and LOG are independent. Lines are stored
 * as-is, each followed by '\n', bytes in total from bsk_journal_capture_data(); no lost line
 * (nothing is lost while it fits) and no rxflood line (nothing is muted). The first line that
 * does not fit stops it as full, and no later line enters; a split frame is whole or absent.
 * start discards the previous recording and begins a new one; stop ends it and the recording
 * stays until the next start. Reading also happens from the task that unloads it once stopped:
 * the session task does not write it again before a start, which HOST does not serve while
 * unloading (bsk_host.h). */
typedef struct {
    bool     have;   /* A recording has started since boot. */
    bool     run;    /* It is running. */
    bool     full;   /* It stopped full. */
    uint32_t lines;
    size_t   bytes;  /* Including line terminators. */
    size_t   size;   /* Buffer capacity. */
} bsk_journal_capture_t;
void        bsk_journal_capture_init(char *buf, size_t size);
void        bsk_journal_capture_start(void);
void        bsk_journal_capture_stop(void);
void        bsk_journal_capture(bsk_journal_capture_t *s);   /* Copy the recording's state. */
const char *bsk_journal_capture_data(void);                  /* The recorded lines, .bytes long. */

/* Lines lost since boot through rate limiting, ring overflow or failed output. */
uint32_t bsk_journal_dropped(void);

/* Shared lowercase session, motion and error tokens for journal output and HOST t. Pass a valid
 * value of the corresponding enum. */
const char *bsk_state_name(uint8_t state);
const char *bsk_motion_name(uint8_t state);
const char *bsk_err_token(bsk_err_t e);

#endif
