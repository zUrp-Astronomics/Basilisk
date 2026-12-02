/* The rogue host, the host-line target: what the bench sends over USB, how the board's framing cuts it into lines, and
 * what each line must receive. Used by fuzz_host (fuzz_session.c compiled with FZ_HOST), which hands the lines to the
 * real HOST layer (components/host/host.c) on top of the real SESSION and the rogue lens.
 *
 * Nothing here calls host.c: the framing is copied by hand from rx_task (components/host/host_usb.c, not compiled on
 * the host), the expected forms are written by hand from PROTOCOL.md, command by command, at the head of
 * rogue_host.c. */
#ifndef ROGUE_HOST_H
#define ROGUE_HOST_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "bsk_contract.h"
#include "fuzz.h"

/* ─────────────── the framing ───────────────
 * rx_task (components/host/host_usb.c), copied by hand, byte by byte: `\r` ignored everywhere; at line start, blanks
 * (space, tab) and `\n` skipped; a line starting with `:` is Moonlite and ends at `#`, a `\n` abandons it (orphan `:`);
 * any other line ends at `\n`; a NUL, or a 256th byte (USB_LINE_MAX − 1 = 255 at most), discards the whole line up to
 * its end. An empty line is not delivered. The delivered line keeps its leading `:`, without its terminator: that is
 * what bsk_host_line receives (bsk_host.h). */
#define RHOST_LINE_MAX 255u

/* The version the bench passes to bsk_host_init, returned by `v` (PROTOCOL.md § 2). */
#define RHOST_VERSION "1.3"

typedef struct {
    char   l[RHOST_LINE_MAX + 1];
    size_t n;
    bool   discard, moon;
} framer_t;

/* One received byte. True: a line is delivered in `line` (RHOST_LINE_MAX + 1 bytes), NUL-terminated. */
bool frame_byte(framer_t *c, uint8_t o, char *line);

/* ─────────────── line families ─────────────── */

typedef enum {
    F_V, F_F, F_FN, F_M, F_R, F_E, F_G, F_A, F_AX, F_D, F_S, F_C, F_O, F_L, F_J, F_JS, F_JX, F_JG, F_I, F_K, F_KN, F_Q,
    F_P0, F_P1, F_B, F_Z, F_X, F_T, F_NOCAP,                /* lower case: a line PROTOCOL.md does not know */
    F_DEBUG, F_LOG, F_CUSTOM, F_CUSTOM_BAD, F_UPPER,        /* upper case */
    F_ML_GP, F_ML_GN, F_ML_GI, F_ML_GV, F_ML_GT, F_ML_GC, F_ML_GD, F_ML_GH, F_ML_SN, F_ML_FG, F_ML_FQ, F_ML_MUTE,
    F_N
} rhost_fam_t;

extern const char *const RHOST_FAM[F_N];

/* The family of a line delivered by the framing, read by hand (PROTOCOL.md § 1 rule 2, § 2 to § 4). */
rhost_fam_t rhost_family(const char *l);

/* A line whose reply may be deferred (BSK_HOST_LATER, bsk_host.h): CUSTOM, q, js, jx. Its bound, in µs of virtual time
 * since the line, injected step delays removed: at the head of rogue_host.c. */
bool     rhost_deferrable(rhost_fam_t f);
uint64_t rhost_bound_us(rhost_fam_t f);

/* ─────────────── the judgement ─────────────── */

enum { HV_END, HV_BUFFER, HV_LINE, HV_LENGTH, HV_OK, HV_FORM, HV_P4, HV_B4, HV_N };

typedef struct {
    int  k;                     /* HV_*, -1: the reply passes */
    char why[300];
} rhost_verdict_t;

/* What the bench keeps by hand from past lines: the log mode (LOG), the LED ceiling (k). */
typedef struct {
    int      journal;           /* 0 off, 1 LOG ON, 2 LOG ALL */
    unsigned ceiling;           /* 100 at board start (PROTOCOL.md § 2, `k`) */
} rhost_model_t;

/* What the bench saw of a line: the snapshot read just before it, and what it submitted (bsk_session_command, through
 * --wrap) with that command's first ack. */
typedef struct {
    rhost_fam_t   fam;
    bsk_status_t st;
    unsigned     deposits;
    bsk_cmd_t    cmd;           /* the last command submitted */
    bool         first_seen;
    bsk_ack_t    first;         /* its first ack */
    uint64_t     now_us;        /* the instant of the line (`x`) */
} rhost_line_t;

/* Judges the reply bsk_host_line returned (`end`: its return value; `later`: BSK_HOST_LATER) or, with `is_final`, the
 * one bsk_host_later returned after a BSK_HOST_LATER. Updates the model (LOG, k). */
void rhost_judge(rhost_verdict_t *v, rhost_model_t *m, const rhost_line_t *h, const char *line, const char *rep,
                 const char *end, bool later, bool is_final);

/* A line made readable for a message: a byte outside 0x20..0x7E, or `\`, written \xHH; at most 60 source bytes.
 * A static buffer, rewritten on each call. */
const char *rhost_vis(const char *s);

/* LOG: the mode the line requests per PROTOCOL.md § 3 (0, 1, 2), or -1 if it requests none. */
int rhost_log(const char *l);

/* Well-formed CUSTOM WRITE <h><b>: the data byte the board must send, 0x30 + (h << 4 | b) (PROTOCOL.md § 3.1); -1
 * otherwise. */
int rhost_custom_write(const char *l);

/* ─────────────── the generator ───────────────
 * A line of the grammar of PROTOCOL.md § 2 to § 4, at the limits, with its terminator (`\n`, or `#` for Moonlite),
 * sometimes with leading blanks and `\r`; or arbitrary bytes (1 to 300, NUL, `\n`, `#`, `:` included) that the framing
 * cuts. Returns the number of bytes written to b (cap ≥ 320). */
size_t rhost_bytes(fz_rng_t *r, uint8_t *b, size_t cap);

#endif
