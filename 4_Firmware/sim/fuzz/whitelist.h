/* The model of the bench_core whitelist, written by hand (P5, fuzz.h): shared by fuzz_bench.c (bsk_bench_send compared
 * to the model) and fuzz_session.c (every frame SESSION sends passes the model for the current declaration). Its
 * sources are cited at the head of fuzz_bench.c; it calls nothing from components/bench_core/bench_core.c. */
#ifndef WHITELIST_H
#define WHITELIST_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "bsk_phy.h"

/* ─────────────────────────── the model, by hand ─────────────────────────── */

/* The size of each listed message, type included: 7_Docs/E-Mount/protocol.md § 4.1, the types PROTOCOL.md § 1 rule 7
 * admits. */
static inline unsigned msg_size(uint8_t type)
{
    if (type == 0x01) return 33;
    if (type == 0x03) return 21;
    if (type == 0x04) return 14;
    if (type == 0x07) return 2;
    if (type == 0x08) return 9;
    if (type == 0x09) return 5;
    if (type == 0x0A) return 17;
    if (type == 0x0B) return 3;
    if (type == 0x0D) return 2;
    if (type == 0x10) return 2;
    if (type == 0x1C) return 1;
    if (type == 0x1D) return 5;
    if (type == 0x3F) return 2;
    if (type == 0x40) return 19;
    return 0;
}

/* A 19-byte 0x40 message [0x40][Main][Sub][data…], for declaration `d` (its raw value). */
static inline bool channel_ok(const uint8_t *m, int d)
{
    uint8_t main = m[1], sub = m[2], data = m[3];
    if (d != 1 && d != 2) return false;                                    /* bsk_bench_lens_t: OTHER and outside the enumeration */
    if (main == 'V' && sub == 0x00) return true;                           /* PROTOCOL.md § 3.1: the 0x40 list, any Samyang */
    if (main == 'F' && (sub == 0xFA || sub == 0xFB || sub == 0x32)) return true;
    if (main == 'M' && (sub == 0x00 || sub == 0x31)) return true;
    if (d != 2 || main != 'P') return false;                               /* the exception: the declared 135 only */
    if (sub == 0xFA) return data != 0x53;                                  /* PROTOCOL.md § 3.1: 0x53 sets the MTF flag */
    if (sub == 0x38)                                                       /* PROTOCOL.md § 3.1: 0x30 + (h << 4 | b), h, b from 0 to 2 */
        return data == 0x30 || data == 0x31 || data == 0x32 || data == 0x40 || data == 0x41 || data == 0x42 || data == 0x50 ||
               data == 0x51 || data == 0x52;
    return false;
}

static inline bool admitted(const bsk_frame_t *f, int d)
{
    size_t i = 0;
    if (f->len == 0 || f->len > 247) return false;                         /* BSK_MSG_MAX = 255 − 8 (bsk_phy.h) */
    while (i < f->len) {
        unsigned t = msg_size(f->msg[i]);
        if (t == 0 || i + t > f->len) return false;                         /* not listed, or does not tile exactly */
        if (f->msg[i] == 0x40 && !channel_ok(f->msg + i, d)) return false;
        i += t;
    }
    return true;
}

#endif
