/* The decoded lens state, private to SESSION: lens_rx.c is the only decoder of received frames, so
 * every consumer reads the same fields under the same validity rules. SESSION task. */
#ifndef BSK_LENS_RX_H
#define BSK_LENS_RX_H

#include <stdbool.h>
#include <stdint.h>

#include "bsk_contract.h"
#include "bsk_phy.h"

/* The published fields. Data offset k of a message is msg[k + 1] of its frame (msg[0] is the
 * type). Every field is zero after lens_rx_forget. */
typedef struct {
    /* have05/have06 mean a sufficiently long periodic frame was decoded after loop startup and
     * has not gone stale. */
    bool     have05, have06;
    /* Valid 0x08 aperture range: both codes in BSK_AP_CODE_MIN..MAX and minimum <= maximum. */
    bool     have08;
    /* 0x05 data offset 60; zero before valid data or after staleness. */
    uint8_t  move;
    /* The last decoded 0x05 carries this optional offset: a shorter 0x05 clears the flag rather
     * than leaving the old byte valid (mf, oss, barrel button). Staleness also clears
     * have62/have64 with have05. */
    bool     have62, have64, have66;
    /* Raw 0x05 data offsets 62, 64 and 66 from the last frame containing each field, initially
     * zero. Read them only behind their flag. */
    uint8_t  o62, o64, o66;
    /* Published aperture codes are in BSK_AP_CODE_MIN..MAX or zero for unknown. Out-of-domain
     * input is invalidated, never clamped; consumers need not repeat domain validation. */
    /* 0x05 data offsets 17-18 when offset 19 bit 0 enables ring-aperture reporting; otherwise
     * zero. */
    uint16_t ap_ring;
    /* Current aperture from 0x05 offsets 0-1, in units of 256(Av + 16). */
    uint16_t ap;
    uint16_t ap_min, ap_max;          /* 0x08 data offsets 0-1 and 2-3; zero unless have08. */
    /* Position from 0x06 data offsets 2-3, valid with have06. Do not clamp it to command limits:
     * the lens can physically sit at a stop excluded by the safety margin. */
    uint16_t pos;
    /* Tightened 0x06 limits form a nonempty interval in 0..65535. lim implies have06; have06
     * alone does not imply usable limits. */
    bool     lim;
    /* 0x06 data offsets 7-8 and 9-10, tightened by LIMIT_MARGIN. Signed 32-bit storage avoids
     * wraparound near either endpoint; zero unless lim. */
    int32_t  fmin, fmax;
    uint32_t rx06;                    /* Decoded 0x06 count. */
    /* Most recently processed frame contained a 1D acknowledgement after 0x06. */
    bool     ack1d;
    /* Likewise for a 1C acknowledgement, regardless of its data byte. */
    bool     ack1c;
    /* LensType2 from the init 0x07 reply's data offsets 9-10; zero (unknown) unless that reply
     * had at least 12 bytes. */
    uint16_t lens_type2;
    /* A requested initialization identity reply of at least four bytes has been decoded. */
    bool     have_id;
    /* Persistent mark identity: 0x07 data offsets 0-1, then 9-10 (or offset 2 and zero for the
     * short form), followed by 0x08 data offset 0. The last byte is zero before that reply. This
     * layout is part of stored-key compatibility; changing it hides existing marks. */
    uint8_t  id[5];
    /* Nominal focal length from 0x05 data offsets 26-27, in tenths of a millimetre. */
    uint16_t focal_nominal;
    char     name[BSK_LENS_NAME_SIZE];   /* Validated 0x3F name; empty when unavailable. */
} lens_rx_t;

/* The published state, read-only for consumers; valid for the life of the program. */
const lens_rx_t *lens_rx(void);

/* Reset all published fields and close periodic-data admission for a new session. */
void lens_rx_forget(void);

/* Admit 0x05/0x06 only after this session starts its loop. Late data from a previous session or
 * an already-streaming lens must not supply the next session's position, limits, ring state or
 * mark key. Repeated calls leave the open window unchanged until forget. */
void lens_rx_loop(void);

/* Update decoded state and return the leading message type. Return zero for pre-loop or short
 * 0x05/0x06, preventing loss-timer refresh and downstream processing. 0x07 and 0x08 are
 * deliberately read only as replies to the requests of the initialization, by lens_rx_id and
 * lens_rx_08: here they change no identity or aperture field. */
uint8_t lens_rx_frame(const bsk_frame_t *f);

/* Invalidate state consumed while a periodic stream is absent. For 0x06 clear measurement and
 * limits. For 0x05 clear have05/have62/have64 (mark key, ring role, mf, oss), movement and
 * current aperture. Other optional bytes remain protected by their flag or read only on a new
 * decoded frame. Retain ring-aperture history so a changed value on stream return still counts
 * as an input; retaining diagnostic offset 66 avoids inventing a change. */
void lens_rx_stale(uint8_t type);

/* Check the payload length required by the initialization step; a correlated reply can still be
 * truncated. Call before decoding the identity of a 0x07 or the homing result of a 0x10. A 0x08
 * is decoded before this judgement: lens_rx_08 checks the lengths it reads. An empty name is
 * permitted. */
bool lens_rx_full(const bsk_frame_t *r);

/* Decode a correlated initialization 0x07 after lens_rx_full succeeds. Unsolicited identity
 * frames must not change the mark key, recognition or bench_core declaration. */
void lens_rx_id(const bsk_frame_t *r);

/* Decode the reply correlated with the initialization 0x08, before lens_rx_full judges it: from
 * three bytes the identity byte of the mark key, from MIN08 bytes the aperture range. Unsolicited
 * 0x08 frames must not change the mark key, whose change stops a return to the mark and files a
 * later mark under another lens, or the aperture range: the range read at initialization stays
 * valid, so a lens republishing it in session is ignored. */
void lens_rx_08(const bsk_frame_t *r);

/* Decode the 0x3F name; clear it on invalid input and return true only for a nonempty valid
 * name. */
bool lens_rx_name(const bsk_frame_t *r);

/* Requires a complete 0x10 reply; true when its result byte reports homing failure. */
bool lens_rx_home_failed(const bsk_frame_t *r);

#endif
