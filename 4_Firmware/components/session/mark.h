/* The mark, private to SESSION: its persistence for the current lens/focal key, and the barrel
 * button's measurement. cmd.c owns what each gesture does and whether it is admitted; this module
 * owns the stored value, the observed approach direction and the press duration. SESSION task. */
#ifndef BSK_SESSION_MARK_H
#define BSK_SESSION_MARK_H

#include <stdbool.h>
#include <stdint.h>

#include "bsk_contract.h"
#include "bsk_journal.h"
#include "bsk_mark.h"

/* Session initialization: drain available STORE results and reset all local queue accounting and
 * state. */
void mark_init(void);

/* Forget key, cached mark, direction and press state without touching stored values, pending
 * write completion or queue ordinals. */
void mark_forget(void);

/* Consume lens_rx's accepted message type: 0x06 updates observed direction; 0x05 may change the
 * key and trigger a reload. The identity bytes of 0x07 and 0x08 are read in initialization, before
 * the loop admits any 0x05, so the first 0x05 is what makes them part of the key. */
void mark_frame(uint8_t type);

/* Drain STORE results each step and retry reads whose submission was refused by a full queue. */
void mark_poll(void);

/* Set or clear the current key's mark. E_OK means submitted, not committed; mark_written
 * supplies completion. Both require a key (E_NOCAP) and reject a pending write or full queue with
 * E_BUSY, changing nothing; mark_set is also E_BUSY until mark_written has consumed the previous
 * result (a long press handled in the step that collected it). Only mark_set requires measured
 * limits and a position within them (E_LIMIT); mark_clear does not. */
bsk_err_t mark_set(int32_t arg);
bsk_err_t mark_clear(void);

/* Consume the write outcome once: true with *ok for success/failure, false while pending or
 * already consumed. */
bool mark_written(bool *ok);

/* Read the current committed/cached mark, including approach direction for RESTORING. False
 * leaves the output unchanged. */
bool mark_get(bsk_mark_t *m);

/* Current key, empty when unavailable; RESTORING compares it with its captured starting key. */
const char *mark_key(void);

/* Direction of the last measured position change, or UNKNOWN; RESTORING uses it when already at
 * the destination. */
uint8_t mark_dir(void);

/* Committed user set/clear counts since initialization, modulo 2^16. Key changes, reads and
 * session forget do not increment them. */
uint16_t mark_sets(void);
uint16_t mark_clears(void);

/* Distinguish a pending or not-yet-submitted read from a completed absent-key result. False also
 * covers having no key. */
bool mark_loading(void);

/* Latest completed read of the current key failed, rather than found no value. Cleared on key
 * change; startup uses it for skip=storeer. */
bool mark_failed(void);

/* Called for each decoded 0x05 at t. Return true on release with gesture class, the session state
 * captured at press start (*at) and whether observation was interrupted (*lost): a 0x05 without
 * offset 64, or more than BTN_GAP_US between two 0x05 carrying it, during the press or before it
 * was seen down. An interrupted press's duration is not the press's. cmd_button, not this
 * function, decides whether *lost or the starting state permits an action. */
bool mark_button(uint64_t t, uint8_t state, bsk_btn_t *press, uint8_t *at, bool *lost);

#endif
