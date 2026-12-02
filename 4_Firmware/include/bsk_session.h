/* SESSION owns power sequencing, recovery and published status. Advance it and submit commands
 * on one task. Frame sends can block in PHY; this API is not a nonblocking scheduler. */
#ifndef BSK_SESSION_H
#define BSK_SESSION_H

#include <stdbool.h>
#include <stdint.h>

#include "bsk_contract.h"
#include "bsk_store.h"

/* Recovery position: active motion target or latest READY position, with lens/focal-length key
 * and approach direction. Recovery prefers it over the mark for the same key. Caller-owned
 * storage may survive a warm reset through RTC_NOINIT; restore.c owns its contents. */
typedef struct {
    char     key[BSK_STORE_KEY_MAX];   /* Empty key means no saved position. */
    uint16_t pos;
    uint8_t  dir;                      /* bsk_approach_t. */
    /* FNV-1a integrity check over key, position and direction; restore.c rejects mismatches. */
    uint32_t sum;
} bsk_session_keep_t;

/* Timeout parameters in milliseconds; keep and warm configure recovery storage. */
typedef struct {
    uint32_t handshake_ms;   /* Each LENS_CS handshake wait. */
    uint32_t init_ms;        /* Each 0x01 attempt, plus 0x07, 0x0B, 0x09 and 0x0D. */
    uint32_t name_ms;        /* 0x3F name request. */
    uint32_t info_ms;        /* 0x08 and initialization/soft-reset 0x0A. */
    uint32_t init_home_ms;   /* Initialization 0x10. */
    uint32_t home_ms;        /* Driver homing 0x10. */
    uint32_t still_ms;       /* Stillness after driver homing. */
    uint32_t first05_ms;     /* Initial 0x05 wait; expiration alone is not a failure. */
    uint32_t probe05_ms;     /* Standard-stream 0x05 probe. */
    uint32_t retry_wait_ms;  /* Delay before retrying POWERING; recovery leaves rails on. */
    /* Link loss, in READY or RESTORING, requires both 0x05 and 0x06 to stop; a single stale
     * stream only invalidates its data. FAULT has no link loss: both stopped only invalidate
     * their data. */
    uint32_t lost_ms;
    bsk_session_keep_t *keep;  /* Caller-owned recovery storage, or NULL for internal storage. */
    /* Warm boot: validate saved recovery data at initialization. False clears it without reading
     * it as a position. */
    bool     warm;
} bsk_session_params_t;

/* Fill p with the board's timeouts, internal recovery storage and a cold start. */
void bsk_session_params_default(bsk_session_params_t *p);

/* Initialize OFF with zero failures and no transmission. Validate recovery storage for a warm
 * boot, otherwise clear it. PHY must already be initialized. */
void bsk_session_init(const bsk_session_params_t *p);

/* Advance with real step-entry time in microseconds. Event processing is budgeted; unread events
 * can defer deadline work to the next step. Response waits use event time, while post-action
 * delays use the later of event time and the supplied real-time sample. The clock is not reread
 * at each physical action. */
void bsk_session_step(uint64_t now_us);

/* On the same task, refresh the real-time sample immediately before commands submitted between
 * steps. Otherwise they reuse the last step-entry time. */
void bsk_session_real(uint64_t now_us);

/* Next SESSION/TRANSACTION deadline independent of PHY events, or UINT64_MAX if none. */
uint64_t bsk_session_next(void);

/* Copy the published status, on the session task. */
void bsk_session_status(bsk_status_t *st);

/* Process synchronously on the session task. Delays following what the command does to the lens
 * count from its real time (bsk_session_real); the rest of the session from the last
 * bsk_session_step. Every command receives at least one acknowledgement within the call:
 * ACK_REJECTED alone, or ACK_ACCEPTED then ACK_COMPLETED or ACK_FAILED, now or later.
 * A command outside its contract is rejected first, whatever the state and pending command, and
 * nothing is done or sent: an op the session does not serve (CMD_HOME, CMD_RING_SET, a value
 * outside the enum) gets E_NOCAP; a CMD_LENS_CUSTOM arg outside its domain (bsk_contract.h),
 * E_LIMIT.
 * Motion (until ARRIVED, STALLED or ABORTED) and Custom (until the lens reply) share one in-flight
 * slot; other commands then get E_BUSY, except STOP. Mark writes and held STOPs have independent
 * pending state.
 * Mark commands complete on the storage result or the observed BSK_STORE_WRITE_MS deadline, even
 * after leaving READY. Timeout does not cancel the write; further mark writes and the long button
 * press stay busy until its result is consumed.
 * STOP in READY/RESTORING completes on the 0x1C send result, possibly after pair release (or
 * E_ABORTED if the loop stops first), not on physical stillness. It cannot interrupt homing.
 * Custom is served for the Samyang AF 135 in READY only (E_NOCAP otherwise). It fails on
 * timeout, a reply too short for its data (E_FRAMING), leaving READY (E_ABORTED) or a failed held
 * send; another 0x40 does not end it (bsk_txn.h). A bench_core refusal (E_FORBIDDEN) or an
 * immediate send failure rejects it with that error. After a timeout, a send that may have written
 * (E_BUS_WRITTEN) or abandonment of an emitted request, reply correlation is lost: E_DESYNC
 * blocks reuse until rail shutdown.
 * APERTURE_SET clamps to the published range for a later 0x03, or rejects with E_NOCAP without a
 * range. ATTACH acknowledges admission, with startup outcome in status.
 * Drain acknowledgements after each submission and session step: the eight-entry FIFO drops its
 * oldest on overflow. Draining after each submission keeps at most four queued. */
void bsk_session_command(const bsk_cmd_t *c);

/* Boot-lifetime diagnostics aggregated for HOST DEBUG; nvs is an initialization state rather
 * than a counter. */
typedef struct {
    uint32_t evq_drop;       /* PHY output events discarded because the queue was full. */
    uint32_t ev_back;        /* PHY events whose timestamp precedes the previous delivered event. */
    uint32_t ev_back_us;     /* Largest backward timestamp difference, in microseconds. */
    uint32_t tx_wait_us;     /* Longest PHY UART completion wait, in microseconds. */
    /* Completion timeouts plus sends refused while a previous timed-out transfer remains
     * pending. */
    uint32_t tx_timeout;
    /* Pairs discarded because step-entry time exceeded a frame's allowed lateness window. */
    uint32_t pair_late;
    /* Largest recorded discarded-pair lateness, in microseconds; see bsk_txn_late. */
    uint32_t pair_late_us;
    uint32_t fault_motor;    /* PHY-inferred motor rail fault activations. */
    uint32_t fault_logic;    /* PHY-inferred logic rail fault activations. */
    bsk_store_nvs_t nvs;     /* NVS initialization state, not a counter; see bsk_store_nvs. */
} bsk_session_debug_t;

/* Copy the diagnostics, on the session task. */
void bsk_session_debug(bsk_session_debug_t *d);

/* Next acknowledgement in FIFO order; false when empty. */
bool bsk_session_ack(bsk_ack_t *a);

/* Raw data from the most recent Custom command completed with ACK_COMPLETED; no interpretation
 * is applied here. */
#define BSK_CUSTOM_DATA 16u
void bsk_session_custom_data(uint8_t data[BSK_CUSTOM_DATA]);

/* Third-stop aperture scale, f/1.0 to f/45, shared by SESSION and HOST: X(code, fnum) per
 * third, code = 256(Av + 16) = lround(256 * (2 * log2(f) + 16)), fnum the usual f-number x10; one
 * stop per line. RING (components/session/ring.c) finds the nearest third in codes, without
 * floating point; HOST (components/host/host.c) names a read-back aperture by the nearest usual
 * third. Both columns are checked third by third against a hand-written list
 * (test_session_script, t_thirds). */
#define BSK_APERTURE_THIRDS(X)                                  \
    X(0x1000, 10)  X(0x1046, 11)  X(0x1087, 12)                 \
    X(0x10F9, 14)  X(0x115B, 16)  X(0x11B2, 18)                 \
    X(0x1200, 20)  X(0x1246, 22)  X(0x12A5, 25)                 \
    X(0x12F9, 28)  X(0x135B, 32)  X(0x139D, 35)                 \
    X(0x1400, 40)  X(0x1457, 45)  X(0x14A5, 50)                 \
    X(0x14F9, 56)  X(0x1550, 63)  X(0x15A8, 71)                 \
    X(0x1600, 80)  X(0x1657, 90)  X(0x16A5, 100)                \
    X(0x16EB, 110) X(0x1767, 130) X(0x179D, 140)                \
    X(0x1800, 160) X(0x1857, 180) X(0x18A5, 200)                \
    X(0x18EB, 220) X(0x194A, 250) X(0x19B7, 290)                \
    X(0x1A00, 320) X(0x1A57, 360) X(0x1AA5, 400)                \
    X(0x1AFC, 450)

#endif
