/* The "standard" fake lens, the Tamron F051 (interface and parameters: lens_std.h). Run by test_lens_std, and by
 * test_std through lens_sim_std.c.
 *
 * Sources: 7_Docs/E-Mount/tamron.md and protocol.md; the static analysis of firmware 3.01 of the F051, the only source
 * of tamron.md (tamron.md § 0; 7_Docs/E-Mount/provenance.md, "Evidence is scoped").
 *
 * Citations: "§ n" = section of 7_Docs/E-Mount/tamron.md; "protocol.md § n" = section of
 * 7_Docs/E-Mount/protocol.md. What only the static analysis of the firmware establishes, and tamron.md does not
 * publish, is said as such, without a reference. Marking: [E] established by the analysis, [I] inferred ([I strong]:
 * strongly inferred), [ASSUMED] not established. What is [ASSUMED] and the model must fix is a parameter (lens_std.h).
 *
 * The model follows the lens as tamron.md § 2 describes it: tasks a background loop runs (frame reception,
 * deferred replies, homing, transmission), a task the frame interrupt walks (frame routine, flow construction, end
 * of jobs and acks), two interrupts that queue 0x05 then 0x06, and the startup sequencer (handshake, putting into
 * service).
 *
 * ── Physical layer (§ 2.8, what the model follows of it; cited as "Couche physique" by sim/test and tamron.md) ──
 *   Handshake, in two steps [E]:
 *     1. at startup, the lens waits for BODY_CS high, raises LENS_CS, configures its serial port, waits for its
 *        receive line high;
 *     2. at a later step of its sequencer, it waits for BODY_CS low, with no deadline, arms reception and lowers
 *        LENS_CS at once: the link is open.
 *   Rate: 750 000 baud, 8N1, outside 0x0C (protocol.md § 1.2) [E].
 *   Transmission [E]: a queued frame leaves only once LENS_CS has been low for more than 500 µs and BODY_CS low
 *   for more than 50 µs. There is only one frame in the queue: a frame queued before the previous one leaves
 *   replaces it (counted in `replaced`). Departure: LENS_CS raised, empty loops, then the first byte. Transmission
 *   reads the buffer byte by byte: the model reads each byte from the buffer at the moment it leaves. End: the
 *   background task lowers LENS_CS when it sees the last byte out, or 200 µs after finding it not yet out [E].
 *   Reception [E]: every received byte is written into a 3072-byte ring, BODY_CS high or low; the BODY_CS rising
 *   edge opens the slot, the falling edge closes it: the frame starts at the start of the slot and its length is
 *   its length field, not the count of received bytes; writing resumes at the end of that length (at the start of
 *   the ring if fewer than 501 bytes remain). No receive deadline.
 *   Class 1 sequence (§ 2.5) [E]: a received class 1 frame sets the flow counter to its sequence; each frame
 *   routine in flow increments it, and 0x05/0x06 carry its low byte. Initial value 0xffff.
 *   Parameterised ([ASSUMED]): boot_us, hs_us (sequencer delays), lens_cs_lead_us (the empty loops have an established
 *   count, not a duration), lens_cs_tail_us (latency of the background loop, capped by the 200 µs fallback counted
 *   from the first pass that finds the byte not yet out), tx_poll_us, loop_us, defer_us.
 *
 * Declared simplifications:
 *   S1 — one latency per background task (loop_us, defer_us, tx_poll_us); the order of the loop's tasks is not
 *        followed. The background tasks run in the order: transmission, reception, deferred reply, homing.
 *   S2 — handshake: the lens is in the serial link mode with the body (§ 6.2, § 10: the level of a pin at startup,
 *        low [I strong]; that pin is its serial receive line [E]) and its receive line is high as soon as it waits
 *        for it (the interface does not carry its level). The deadlines of the first step (around 15 s [I]) are
 *        not followed: without BODY_CS high, it waits.
 *   S3 — the focus motor moves at constant speed (steps_per_s) towards its target, without ramp; the servo is
 *        "settled" when the position reaches the target. The motor's target is the job's, bounded by the hard end
 *        stops. The job put to rest after its ack stops the motor where it is (its commanded speed set to 0,
 *        § 4.1) [I]; the stop job (0x1C) keeps the position (§ 4.5).
 *   S4 — what the flow publishes: only the focus fields tamron.md § 2.5 names are computed — 0x05 offset 22 (bits
 *        6 and 7), 0x06 offsets 0 and 1 (block 1), 0x06 offsets 2-10 (block 2: position, offset 6, software
 *        limits). Every other byte of the blocks keeps the value of the zeroed RAM: unmodelled (§ 9). The
 *        published position is the mechanical position, not "the commanded position of two ticks earlier"
 *        (§ 2.5).
 *   S5 — the iris is not modelled: it reduces to what the flow publishes, and the model publishes none of its
 *        fields. 0x03 is accepted without effect; 0x1B sets the "waiting" state, and the condition on the iris
 *        module that makes its reply ready is a delay (iris_1b_us); its reply carries r1b (§ 5.4).
 *   S6 — 0x1D is modelled only in unit 0 (steps, absolute or relative), and in the refused units (1 and 2
 *        absolute, 1 and 3 relative); without cycle wait (bit 3), without oscillation (bits 4-5, offset 2), direct
 *        arrival (bits 6-7 at 0 or 3). The rest (unit 3 absolute, 2 relative, cycle wait, oscillation, imposed
 *        arrival) is counted unmodelled: the job is set (it evicts the previous one, § 4.4) then dropped, with no
 *        movement nor ack.
 *   S7 — in a frame interrupt, the flow construction task runs before the frame routine, and the pickup of a job
 *        (motor tick) after both, at the same instant.
 *   S8 — homing starts no job: its referencing lasts homing_ref_us, then the position jumps to home_pos if focus
 *        was part of it (bit 3 of 0x10). A 0x1C or a 0x1D during a homing puts the model out of model (§ 3:
 *        interaction [ASSUMED]).
 *   S9 — the lens does not receive its own transmission (transmit and receive on two lines; if they shared a wire,
 *        each reply would shift the body's next frame, and none would get through) [I]. */
#include "lens_std.h"

#include <string.h>

#define MS 1000u

/* ── The constant replies, rebuilt from the fields tamron.md § 1.2 publishes; every byte tamron.md declares
 *    unpublished is zero ── */
/* 0x01: the type map of tamron.md § 1.2 (01-0D, 10, 14-17, 19, 1B-1D, 1F, 22, 28, 2E, 2F, 34, 35, 3A-3D, 3F),
 * offsets 0-7, by the rule of protocol.md § 7.1 */
static const uint8_t R01[33] = {0x01, 0xFF, 0x9F, 0x78, 0x5D, 0x82, 0x60, 0x18, 0x5E};
/* 0x07: offset 0 = 01, offsets 1-2 = 03 70 (protocol.md § 7.7), 5-6 = version 3.01 little-endian,
 * 8 = A0, 9-10 = LensType2 0xC134, 15-18 = the constant of protocol.md § 7.7 (tamron.md § 1.2) */
static const uint8_t R07[35] = {
    0x07, 0x01, 0x03, 0x70, 0x00, 0x00, 0x01, 0x03, 0x00, 0xA0, 0x34, 0xC1, 0x00, 0x00, 0x00, 0x00, 0x60, 0x92,
    0x86, 0x5E};
/* 0x08: offsets 0-3 = the aperture range, f/2.9 (0x1312) to f/22.6 (0x1900); 27-30 and 85 bit 7, written by
 * handle() (tamron.md § 1.2) */
static const uint8_t R08[202] = {0x08, 0x12, 0x13, 0x00, 0x19};
static const char NAME3F[] = "E 24mm F2.8 F051"; /* 0x3F, offsets 1-64, then zeros (§ 1.1, § 1.2) */
/* 0x0A: the capability mask, field by field (§ 1.2, protocol.md § 7.10): offsets 0-2, the 18 blocks of 0x05
 * (bits 0-17); offset 8, the 8 blocks of 0x06; every other offset zero */
static const uint8_t MASK0A[17] = {0x0A, 0xFF, 0xFF, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF};
static const uint8_t SIZE05[19] = {1, 8, 1, 8, 3, 10, 28, 2, 6, 1, 2, 8, 6, 6, 6, 1, 6, 3, 3}; /* protocol.md § 7.5 */
static const uint8_t SIZE06[9] = {1, 2, 11, 9, 4, 6, 7, 45, 4};  /* protocol.md § 7.6 */

/* ── Guards (§ 2.2) and consumed lengths (protocol.md § 4.1) ── */
enum { G_ZERO, G_INIT, G_FREE, G_FLOW, G_NONE };
static uint8_t guard(uint8_t t)
{
    switch (t) {
    case 0x01: case 0x07: case 0x08: case 0x09: case 0x0B: case 0x0C: case 0x0D: case 0x10: case 0x14:
    case 0x15: case 0x16: case 0x19: case 0x1B: case 0x26: case 0x28: case 0x34: case 0x3D: case 0x3E:
    case 0x3F:
        return G_INIT;                    /* init phase and free state */
    case 0x0A: case 0x35:
        return G_FREE;                    /* free state, any phase */
    case 0x03: case 0x1C: case 0x1D: case 0x1F: case 0x22: case 0x2E: case 0x2F: case 0x3C:
        return G_FLOW;                    /* flow phase */
    case 0x04: case 0x3A: case 0x3B:
        return G_NONE;                    /* no guard */
    default:
        return G_ZERO;                    /* always refused */
    }
}

static uint16_t consumed(uint8_t t)
{
    switch (t) {
    case 0x01: return 33;  case 0x03: return 21;   case 0x04: return 14; case 0x07: return 2;
    case 0x08: return 9;   case 0x09: return 5;    case 0x0A: return 17; case 0x0B: return 3;
    case 0x0C: return 2;   case 0x0D: return 2;    case 0x10: return 2;  case 0x15: return 1032;
    case 0x16: return 2;   case 0x19: return 2;    case 0x1B: return 6;  case 0x1C: return 1;
    case 0x1D: return 5;   case 0x1F: return 14;   case 0x22: return 3;  case 0x26: return 2;
    case 0x28: return 2;   case 0x2E: return 3;    case 0x2F: return 3;  case 0x34: return 24;
    case 0x35: return 2;   case 0x3A: return 24;   case 0x3B: return 8;  case 0x3C: return 8;
    case 0x3D: return 24;  case 0x3E: return 9;    case 0x3F: return 2;
    default:   return 0;   /* 0x14: does not return (§ 6.1) */
    }
}

/* ─────────────────────────── parameters ─────────────────────────── */

void lstd_params_default(lstd_params_t *p)
{
    memset(p, 0, sizeof *p);
    p->byte_us = 13;              /* 10 bits (8N1) at 750 000 baud = 13.3 µs (protocol.md § 1.2) */
    /* Empty loops of an established count (§ 2.8): about 50 to 65 µs if one turn takes 1.3 to 1.6 µs [I]. */
    p->lens_cs_lead_us = 60;
    /* The background task lowers LENS_CS at the first pass that sees the last byte out: its latency is not
     * readable [ASSUMED]. 0 is what a real Sony shows (protocol.md § 1.4); the tests also play several hundred µs, like
     * the 135. */
    p->lens_cs_tail_us = 0;
    p->tx_poll_us = 0;            /* [ASSUMED] */
    p->boot_us = 20 * MS;         /* [ASSUMED] */
    p->hs_us = 2 * MS;            /* [ASSUMED]: empty loops and the serial port configuration */
    p->loop_us = 500;             /* [ASSUMED]; order of magnitude of other lenses' init replies */
    p->defer_us = 500;            /* [ASSUMED] */
    p->service_us = 50 * MS;      /* [ASSUMED] */
    p->frame_period_us = 0;       /* the falling edge of an input, the VD [I]; the internal clock [ASSUMED] (§ 2.5) */
    p->q05_us = 1 * MS;           /* [ASSUMED]: the instants of these interrupts are not read */
    p->q06_us = 3 * MS;           /* [ASSUMED]; later than 0x05 and its transmission (97 bytes, 1.3 ms) */
    p->homing_busy_us = 5 * MS;   /* [ASSUMED]: a busy wait of a fixed number of turns (§ 3) */
    /* [ASSUMED]; the Sony 55 mm replies 10 00 about 0.9 s after the 0x10 (LexOptical's nex7-sony-55mm-init.txt, lines
     * 20-21, protocol.md § 0) */
    p->homing_ref_us = 600 * MS;
    p->homing_fails = false;      /* [ASSUMED] */
    p->iris_1b_us = 30 * MS;      /* [ASSUMED] */
    p->serial = 0;                /* [ASSUMED]: computed from eight ASCII digits of the lens memory (§ 1.2) */
    p->steps_per_s = 20000;       /* [ASSUMED]: 350 steps per motor tick (§ 4.1), tick [ASSUMED] */
    p->lim_low = 16384;           /* [I]: read from flash, never measured (§ 4.3) */
    p->lim_high = 22743;
    p->soft_low = 16384;          /* [ASSUMED]: taken equal to the target limits (§ 4.3) */
    p->soft_high = 22743;
    p->soft_margin = 0;           /* [ASSUMED] */
    p->hard_low = 15027;          /* [I]: § 4.3 */
    p->hard_high = 24216;
    p->initial_position = 16384;  /* [ASSUMED] */
    p->home_pos = 16384;          /* [ASSUMED] */
}

/* ─────────────────────────── outputs ─────────────────────────── */

static void out_push(lstd_t *l, lstd_out_kind_t kind, uint8_t v)
{
    if (l->out_n == LSTD_OUT_CAP) {
        l->oom = true;
        l->oom_why = "output queue full (the bench does not drain it)";
        return;
    }
    l->out[(l->out_head + l->out_n) % LSTD_OUT_CAP] = (lstd_out_t){l->now, kind, v};
    l->out_n++;
}

static void set_lens_cs(lstd_t *l, bool high)
{
    if (l->lens_cs == high) return;
    l->lens_cs = high;
    l->t_lens_cs = l->now;
    out_push(l, LSTD_OUT_LENS_CS, high ? 1 : 0);
}

static void unmodelled(lstd_t *l, uint8_t type, const char *why)
{
    l->unmodelled[type]++;
    l->unmodelled_why = why;
}

static void out_of_model(lstd_t *l, const char *why)
{
    l->oom = true;
    l->oom_why = why;
}

static bool running(const lstd_t *l) { return l->powered && !l->blocked && !l->oom; }

/* ─────────────────────────── motor (S3) ─────────────────────────── */

static int64_t mech(const lstd_t *l)
{
    uint64_t dist, span;
    if (!l->moving || l->f.frozen_position) return l->m0;
    span = (uint64_t)(l->dir > 0 ? l->target - l->m0 : l->m0 - l->target);
    dist = (l->now - l->t_m0) * l->p.steps_per_s / 1000000u;
    if (dist > span) dist = span;
    return l->m0 + l->dir * (int64_t)dist;
}

static void freeze(lstd_t *l)
{
    l->m0 = mech(l);
    l->t_m0 = l->now;
}

static void motor_to(lstd_t *l, int32_t t)
{
    freeze(l);
    if (t == l->m0) { l->moving = false; return; }
    l->moving = true;
    l->dir = t > l->m0 ? 1 : -1;
    l->target = t;
}

static uint64_t t_arrival(const lstd_t *l)
{
    uint64_t d;
    if (!l->moving || l->f.frozen_position || l->p.steps_per_s == 0) return UINT64_MAX;
    d = (uint64_t)(l->target > l->m0 ? l->target - l->m0 : l->m0 - l->target);
    return l->t_m0 + (d * 1000000u + l->p.steps_per_s - 1) / l->p.steps_per_s;
}

/* Limit flags (§ 2.5, 0x06 offset 0): low / high software limit (within the margin), low / high hard end
 * stop. */
static bool f_soft_low(const lstd_t *l, int64_t pos) { return pos <= (int64_t)l->p.soft_low + l->p.soft_margin; }
static bool f_soft_high(const lstd_t *l, int64_t pos) { return pos >= (int64_t)l->p.soft_high - l->p.soft_margin; }
static bool f_hard_low(const lstd_t *l, int64_t pos) { return pos <= l->p.hard_low; }
static bool f_hard_high(const lstd_t *l, int64_t pos) { return pos >= l->p.hard_high; }

/* ─────────────────────────── transmission ─────────────────────────── */

/* The frame builder: header, checksum, 55, and the single queued frame (§ 2.8). Codes: 1 and 2 -> class 1, the
 * flow sequence (§ 2.5); 3 -> class 2; 4 -> class 3. */
static void queue(lstd_t *l, int b, int code, uint16_t len)
{
    uint8_t *f = l->buf[b];
    uint16_t sum = 0;
    if (len > LSTD_BUF) {
        out_of_model(l, "sent frame longer than its buffer");
        return;
    }
    f[0] = 0xF0;
    f[1] = (uint8_t)len;
    f[2] = (uint8_t)(len >> 8);
    f[3] = (uint8_t)(code <= 2 ? 1 : code - 1);
    f[4] = code <= 2 ? (uint8_t)l->seq : 0;
    for (uint16_t i = 1; i + 3 < len; i++) sum = (uint16_t)(sum + f[i]);
    f[len - 3] = (uint8_t)sum;
    f[len - 2] = (uint8_t)(sum >> 8);
    f[len - 1] = 0x55;
    if (l->pend >= 0) l->replaced++;           /* one frame in the queue: the previous one will not leave */
    l->pend = b;
    l->pend_len = len;
    l->t_pend = l->now;
}

static void reply(lstd_t *l, uint16_t n) { queue(l, LSTD_BREP, 3, (uint16_t)(n + 8)); }

/* Instant the transmit task may raise LENS_CS for the queued frame (§ 2.8). */
static uint64_t t_tx_start(const lstd_t *l)
{
    uint64_t t;
    if (l->pend < 0 || l->tx_state != 0 || l->lens_cs || l->body_cs) return UINT64_MAX;
    t = l->t_pend;
    if (l->buf[l->pend][3] != 1 && l->t_pend + l->f.delay_us > t) t = l->t_pend + l->f.delay_us;  /* fault */
    if (l->t_lens_cs + 501 > t) t = l->t_lens_cs + 501;      /* LENS_CS low for more than 500 µs */
    if (l->t_body_cs + 51 > t) t = l->t_body_cs + 51;        /* BODY_CS low for more than 50 µs */
    t += l->p.tx_poll_us;
    return t < l->busy_until ? l->busy_until : t;
}

static uint64_t t_byte_end(const lstd_t *l)  /* end of byte tx_i */
{
    return l->t_tx + l->p.lens_cs_lead_us + (uint64_t)(l->tx_i + 1) * l->p.byte_us;
}

static uint64_t t_lens_cs_fall(const lstd_t *l)
{
    uint64_t t = l->t_tx + l->p.lens_cs_tail_us;  /* t_tx: end of the last byte, in state 3 */
    return t < l->busy_until ? l->busy_until : t;
}

static void tx_task(lstd_t *l)
{
    if (l->tx_state == 0 && l->pend >= 0 && l->now >= t_tx_start(l)) {
        int b = l->pend;
        l->pend = -1;
        if (l->f.silent) {
            l->silenced++;
            return;
        }
        l->tx = b;
        l->tx_len = l->pend_len;
        if (l->buf[b][3] != 1 && l->f.truncate_after && l->f.truncate_after < l->tx_len) l->tx_len = l->f.truncate_after;
        l->tx_i = 0;
        l->t_tx = l->now;
        set_lens_cs(l, true);
        l->tx_state = 1;
    } else if (l->tx_state == 3 && l->now >= t_lens_cs_fall(l)) {
        set_lens_cs(l, false);
        l->tx = -1;
        l->tx_state = 0;
    }
}

static void tx_byte(lstd_t *l)                  /* the byte is read from the buffer when it leaves */
{
    out_push(l, LSTD_OUT_BYTE, l->buf[l->tx][l->tx_i]);
    l->tx_i++;
    if (l->tx_i == l->tx_len) {
        l->t_tx = l->now;
        l->tx_state = 3;
    }
}

/* ─────────────────────────── flow (§ 2.4, § 2.5) ─────────────────────────── */

static bool granted(const uint8_t *r, int first, int k) { return (r[first + (k - 1) / 8] >> ((k - 1) & 7)) & 1; }

/* § 2.4: at the first 0x0A only (type byte still zero), the granted blocks are laid end to end after the type
 * byte; the end of the blocks is the write pointer. */
static void layout(lstd_t *l, const uint8_t *r)
{
    uint16_t pos;
    if (l->buf[LSTD_B05][5] != 0x05) {
        l->buf[LSTD_B05][5] = 0x05;
        pos = 6;
        for (int k = 1; k < 19; k++) {
            l->pos05[k] = granted(r, 1, k) ? pos : 0;
            if (l->pos05[k]) pos = (uint16_t)(pos + SIZE05[k]);
        }
        l->end05 = pos;
    }
    if (l->buf[LSTD_B06][5] != 0x06) {
        l->buf[LSTD_B06][5] = 0x06;
        pos = 6;
        for (int k = 1; k < 9; k++) {
            l->pos06[k] = granted(r, 9, k) ? pos : 0;
            if (l->pos06[k]) pos = (uint16_t)(pos + SIZE06[k]);
        }
        l->end06 = pos;
        l->w06 = pos;                         /* acks written before are lost */
    }
}

/* What the flow publishes (§ 2.5), reduced by S4. */
static void build_content(lstd_t *l)
{
    int64_t pos = mech(l);
    int sp = l->moving ? l->dir : 0;           /* the sign of the job's speed [I] */
    uint8_t *b;
    if (l->pos05[5]) {                        /* block 5, byte 2: 0x05 offset 22 */
        b = &l->buf[LSTD_B05][l->pos05[5] + 2];
        *b = (uint8_t)((*b & 0x3C) | (sp != 0) << 6 | (l->in_service) << 7);
    }
    if (l->pos06[1]) {                        /* block 1: 0x06 offsets 0-1 */
        b = &l->buf[LSTD_B06][l->pos06[1]];
        b[0] = (uint8_t)((l->in_service ? (l->referenced ? 2 : 1) : 0) |
                         f_soft_high(l, pos) << 3 | f_soft_low(l, pos) << 4 |
                         f_hard_high(l, pos) << 5 | f_hard_low(l, pos) << 6);
        b[1] = (uint8_t)((sp > 0) << 1 | (sp < 0) << 2);   /* direction: increasing = positive speed [I] */
    }
    if (l->pos06[2]) {                        /* block 2: 0x06 offsets 2-10 */
        b = &l->buf[LSTD_B06][l->pos06[2]];
        b[0] = (uint8_t)pos;
        b[1] = (uint8_t)(pos >> 8);
        b[2] = 0;
        b[3] = 0;
        b[4] = (uint8_t)((b[4] & 0xF0) | 0x10);
        b[5] = (uint8_t)l->p.soft_low;
        b[6] = (uint8_t)(l->p.soft_low >> 8);
        b[7] = (uint8_t)l->p.soft_high;
        b[8] = (uint8_t)(l->p.soft_high >> 8);
    }
}

/* The ack is written at the 0x06 write pointer: after the 0x06 (§ 2.5, § 4.4). */
static void ack(lstd_t *l, uint8_t type, uint8_t v)
{
    if (l->w06 + 5u > LSTD_BUF) {
        out_of_model(l, "pending acks longer than the 0x06 buffer");
        return;
    }
    l->buf[LSTD_B06][l->w06] = type;
    l->buf[LSTD_B06][l->w06 + 1] = v;
    l->w06 = (uint16_t)(l->w06 + 2);
}

/* ─────────────────────────── focus job (§ 4) ─────────────────────────── */

enum { J_STOP, J_GOTO, J_REST };   /* the job: stop (0x1C), 0x1D, rest */

static void job_rest(lstd_t *l)
{
    freeze(l);                                  /* commanded speed to 0 (S3) */
    l->moving = false;
    l->jtype = J_REST;
    l->jdone = true;
    l->jnew = l->jengaged = l->jerr = false;
}

/* End condition (§ 4.1, § 4.3). */
static void finish_check(lstd_t *l)
{
    int64_t pos = mech(l);
    if (l->jdone) return;
    if (l->jengaged) {
        if (!l->moving && pos == l->jtarget) {
            l->jdone = true;                    /* servo settled and position = target */
        } else if (l->jtype != J_REST) {
            if (f_hard_high(l, pos) || f_hard_low(l, pos)) l->jdone = true;       /* hard end stop, any direction */
            if (pos < l->jtarget && f_soft_high(l, pos)) l->jdone = true;         /* towards the high limit */
            if (l->jtarget < pos && f_soft_low(l, pos)) l->jdone = true;          /* towards the low limit */
        }
    }
    if (l->jtype == J_STOP) l->jdone = true;    /* the stop is done at the first check */
}

/* Acks (§ 4.4), at the pass of the frame interrupt task: the finished current job is acked then put to rest.
 * Pending acks and the job's origin are not followed: with a single job, from the body, and without the job save
 * by a 0x3C (unmodelled), they decide nothing beyond "the current job is acked". */
static void post_acks(lstd_t *l)
{
    if (l->jtype == J_STOP && l->jdone) {
        ack(l, 0x1C, 0x01);
        job_rest(l);
    }
    if (l->jtype == J_GOTO && l->jdone) {
        ack(l, 0x1D, l->jerr ? 0x01 : 0x00);
        job_rest(l);
    }
}

/* Pickup at the motor tick (§ 4.1) and decoding of 0x1D (§ 4.2). */
static void pickup(lstd_t *l)
{
    int64_t pos = mech(l);
    uint8_t fl = l->jmsg[4];
    uint16_t value = (uint16_t)(l->jmsg[1] | l->jmsg[2] << 8);
    uint8_t unit = fl & 3;
    int32_t t;
    if (l->jdone) return;
    if (l->jtype == J_STOP) {                   /* the stop keeps the position (§ 4.5) */
        motor_to(l, (int32_t)pos);
        l->jnew = false;
        return;
    }
    if (l->jtype != J_GOTO || !l->jnew) return;
    l->jnew = false;
    if ((fl & 0x38) || l->jmsg[3] || (fl >> 6) == 1 || (fl >> 6) == 2 ||
        (!(fl & 4) && unit == 3) || ((fl & 4) && value != 0 && unit == 2)) {
        unmodelled(l, 0x1D, "0x1D: wait for the cycle, oscillation, forced arrival or converted unit (S6)");
        job_rest(l);
        return;
    }
    if (!(fl & 4)) {                            /* absolute */
        if (unit != 0) l->jerr = true;          /* 1 and 2 refused */
        t = unit == 0 ? value : (int32_t)pos;
    } else if (value == 0) {                    /* zero relative: the position, without decoding */
        t = (int32_t)pos;
    } else {                                    /* relative: 1 and 3 refused */
        int16_t s = (int16_t)value;
        int32_t steps = s < 0 ? -(int32_t)s : s;
        if (unit != 0) l->jerr = true;
        t = s < 0 ? (int32_t)pos - steps : (int32_t)pos + steps;
        if (t < 0) t = 0;
        if (t > 0xFFFF) t = 0xFFFF;
    }
    if (l->jerr) {                              /* refused unit: done without movement, 1D 01 */
        l->jdone = true;
        return;
    }
    if (t < l->p.lim_low) t = l->p.lim_low;     /* bounded without error (§ 4.3) */
    if (t > l->p.lim_high) t = l->p.lim_high;
    l->jtarget = (uint16_t)t;
    l->jengaged = true;
    /* § 4.3: at a hard end stop, or at the software limit on the target's side, the job finishes at the first
     * check without movement [I strong] */
    if (f_hard_low(l, pos) || f_hard_high(l, pos) || (t > pos && f_soft_high(l, pos)) || (t < pos && f_soft_low(l, pos)))
        return;
    if (t < l->p.hard_low) t = l->p.hard_low;   /* S3: the motor setpoint bounded by the hard end stops */
    if (t > l->p.hard_high) t = l->p.hard_high;
    motor_to(l, t);
}

/* ─────────────────────────── frame interrupt (§ 2.5) ─────────────────────────── */

static void frame_tick(lstd_t *l)
{
    if (!running(l) || !l->link) return;
    if (l->in_service) {                        /* the frame interrupt task (S7) */
        finish_check(l);
        build_content(l);
        post_acks(l);
    }
    if (l->phase == LSTD_FLOW) {                /* the frame routine, in flow */
        l->seq++;
        l->arm05 = l->arm06 = true;
        l->t_q05 = l->now + l->p.q05_us;
        l->t_q06 = l->now + l->p.q06_us;
    }
    pickup(l);                                  /* the motor tick, armed at the end of the routine */
}

/* The interrupts that queue the flow: length = write pointer + 3, then the pointer returns to the end of the
 * granted blocks (§ 2.5). The 0x05 one disables itself, the 0x06 one disables both [E]. */
static void isr05(lstd_t *l)
{
    l->arm05 = false;
    queue(l, LSTD_B05, 1, (uint16_t)(l->end05 + 3));
}

static void isr06(lstd_t *l)
{
    l->arm05 = l->arm06 = false;
    queue(l, LSTD_B06, 2, (uint16_t)(l->w06 + 3));
    l->w06 = l->end06;
}

/* ─────────────────────────── the 0x02 (§ 2.3) ─────────────────────────── */

static void send_err(lstd_t *l, const uint8_t *f, uint8_t code)
{
    uint8_t *e = &l->buf[LSTD_BERR][5];
    e[0] = 0x02;
    e[1] = f[3];                              /* received class, FF for codes 1 to 3 */
    e[2] = f[5];                              /* type of the first sub-message, FF if it is the culprit */
    e[3] = code;
    e[4] = e[5] = e[6] = e[7] = 0;
    queue(l, LSTD_BERR, 4, 16);
    l->rstate = LSTD_FREE;                    /* clears a deferred reply (§ 2.3) */
}

/* ─────────────────────────── handlers (§ 2.2) ─────────────────────────── */

static void start_job(lstd_t *l, int type, const uint8_t *m)
{
    if (l->hstep >= 0) {
        out_of_model(l, "0x1C or 0x1D during a homing: interaction not established (§ 3, S8)");
        return;
    }
    /* The new job overwrites the previous one without consulting it; the evicted one gets no ack (§ 4.1, § 4.4). */
    l->jtype = type;
    l->jdone = l->jengaged = l->jerr = false;
    l->jnew = true;
    if (type == J_GOTO) memcpy(l->jmsg, m, 5);
}

/* Returns the number of bytes consumed, 0 for a refusal (0x02 code 4). */
static uint16_t handle(lstd_t *l, uint8_t *m, uint32_t rem)
{
    uint8_t t = m[0], g = guard(t);
    uint8_t *r = &l->buf[LSTD_BREP][5];
    uint16_t n;
    if (g == G_ZERO || (g == G_INIT && (l->phase != LSTD_INIT || l->rstate != LSTD_FREE)) ||
        (g == G_FREE && l->rstate != LSTD_FREE) || (g == G_FLOW && l->phase != LSTD_FLOW))
        return 0;
    if (t == 0x14) {                          /* leaves the application (§ 6.1) */
        l->blocked = true;
        return 0;
    }
    n = consumed(t);
    if (n > rem) {
        out_of_model(l, "sub-message longer than the frame: the tiling reads outside the frame (§ 2.2)");
        return 0;
    }
    switch (t) {
    case 0x01: memcpy(r, R01, 33); reply(l, 33); break;
    case 0x03: break;                         /* iris (S5) */
    case 0x04: break;                         /* stores seven fields (§ 4.9), none published by the model */
    case 0x07: memcpy(r, R07, 35); reply(l, 35); break;
    case 0x08:                                /* § 1.2 */
        memcpy(r, R08, 202);
        r[86] = (uint8_t)((r[86] & 0x7F) | (m[1] & 0x80));      /* offset 85: bit 7 of offset 0 of the request */
        r[28] = (uint8_t)l->p.serial;                           /* offsets 27-30 */
        r[29] = (uint8_t)(l->p.serial >> 8);
        r[30] = (uint8_t)(l->p.serial >> 16);
        r[31] = (uint8_t)(l->p.serial >> 24);
        reply(l, 202);
        break;
    case 0x09: memset(r, 0, 12); r[0] = 0x09; reply(l, 12); break;     /* § 1.2: nothing published, zeros */
    case 0x0A: {                              /* § 2.4 */
        if (l->phase == LSTD_INIT) {
            l->phase = LSTD_FLOW;
        } else {
            l->arm05 = l->arm06 = false;      /* the flow stops */
            l->phase = LSTD_INIT;
        }
        r[0] = MASK0A[0];
        for (int i = 1; i < 17; i++) r[i] = MASK0A[i] & m[i];
        layout(l, r);
        reply(l, 17);
        break;
    }
    case 0x0B: r[0] = 0x0B; r[1] = m[1]; r[2] = 0; reply(l, 3); break;  /* § 1.2 */
    case 0x0D: r[0] = 0x0D; r[1] = 0x00; reply(l, 2); break;           /* § 1.2 */
    case 0x10:                                /* § 3 */
        if (m[1] & 0x01) unmodelled(l, 0x10, "0x10 bit 0: the third module (§ 3), not modelled");
        l->hmask = m[1] & 0x0C;
        l->hstep = 0;
        break;
    case 0x19:                                /* § 5.4: 19 00, deferred */
        r[0] = 0x19; r[1] = 0x00;
        l->rstate = LSTD_READY; l->rtype = 0x19; l->t_rstate = l->now;
        break;
    case 0x1B:                                /* § 5.4: waiting */
        l->rstate = LSTD_WAIT; l->rtype = 0x1B; l->t_rstate = l->now;
        break;
    case 0x1C: start_job(l, J_STOP, m); break;
    case 0x1D: start_job(l, J_GOTO, m); break;
    case 0x3F:                                /* § 1.2: offset 0 is not written */
        r[0] = 0x3F;
        memset(r + 2, 0, 64);
        memcpy(r + 2, NAME3F, sizeof NAME3F - 1);
        reply(l, 66);
        break;
    case 0x0C: out_of_model(l, "0x0C: change of link baud rate (§ 5.3)"); break;
    case 0x16: out_of_model(l, "0x16: end of session, effects not established (§ 5.6)"); break;
    case 0x1F: case 0x3C: case 0x34:
        out_of_model(l, "focus work 0x1F, 0x34 or 0x3C: not modelled (§ 4)"); break;
    case 0x35: out_of_model(l, "0x35: stops the stream without changing phase (§ 5.5)"); break;
    default:
        unmodelled(l, t, "accepted type outside what is served, without observable state");
        break;
    }
    return n;
}

/* The dispatcher (§ 2.2, § 2.3), on the frame in place in the ring. */
static void dispatch(lstd_t *l, uint32_t off)
{
    uint8_t *f = &l->ring[off];
    uint16_t len = (uint16_t)(f[1] | f[2] << 8), sum = 0;
    uint8_t code = 0;
    int32_t rem;
    uint32_t p = 5;
    if (len < 8 || off + len > LSTD_RING) {
        out_of_model(l, "frame length outside the slot: the dispatcher reads outside the frame (§ 2.2)");
        return;
    }
    for (uint16_t i = 1; i + 3 < len; i++) sum = (uint16_t)(sum + f[i]);
    if (f[len - 1] != 0x55) code = 1;                                    /* in this order (§ 2.3) */
    else if (f[0] != 0xF0) code = 2;
    else if ((f[len - 3] | f[len - 2] << 8) != sum) code = 3;
    if (code) {
        f[3] = 0xFF;                                                     /* class and type FF */
        f[5] = 0xFF;
        send_err(l, f, code);
        return;
    }
    if (f[3] == 1) l->seq = f[4];                                        /* § 2.5 */
    rem = len - 8;
    while (rem != 0) {
        uint16_t n;
        if (f[p] == 0 || f[p] > 0x3F) {                                  /* type 0, or beyond the bound */
            f[p] = 0xFF;
            send_err(l, f, 4);
            return;
        }
        n = handle(l, &f[p], (uint32_t)rem);
        if (!running(l)) return;
        if (n == 0) {                                                    /* the handler refuses */
            f[p] = 0xFF;
            send_err(l, f, 4);
            return;
        }
        rem -= n;
        p += n;
    }
}

/* ─────────────────────────── deferred replies (§ 2.6) ─────────────────────────── */

static void continuation(lstd_t *l)
{
    uint8_t *r = &l->buf[LSTD_BREP][5];
    if (l->rstate == LSTD_WAIT && l->rtype == 0x1B && l->p.iris_1b_us != UINT64_MAX &&
        l->now >= l->t_rstate + l->p.iris_1b_us) {
        l->rstate = LSTD_READY;                 /* the condition on the iris module (S5) */
        l->t_rstate = l->now;
    }
    if (l->rstate != LSTD_READY || l->now < l->t_rstate + l->p.defer_us) return;
    switch (l->rtype) {
    case 0x10:                                  /* § 3: 10 00, bit 0 = error */
        r[0] = 0x10;
        r[1] = (uint8_t)(l->p.homing_fails ? 0x01 : 0x00);
        reply(l, 2);
        break;
    case 0x19:                                  /* § 5.4: writes only offset 0 */
        r[1] &= 0xF8;
        reply(l, 2);
        break;
    case 0x1B:                                  /* § 5.4 (S5): offset 9 reduced to its bits 0-2 */
        r[0] = 0x1B;
        memcpy(r + 1, l->p.r1b, 10);
        r[10] &= 0x07;
        reply(l, 11);
        break;
    default:
        break;
    }
    l->rstate = LSTD_FREE;
}

/* ─────────────────────────── homing (§ 3) ─────────────────────────── */

static void homing_task(lstd_t *l)
{
    switch (l->hstep) {
    case 0:                                     /* waits for the modules to be in service */
        if (l->in_service) l->hstep = 1;
        break;
    case 1:                                     /* starts referencing the modules of the mask */
        l->t_hstep = l->now;
        l->hstep = 2;
        break;
    case 2:                                     /* the module is referenced (§ 2.5, 0x06 offset 0) */
        l->referenced = true;
        l->hstep = 3;
        break;
    case 3:                                     /* busy wait: the background loop is blocked */
        l->busy_until = l->now + l->p.homing_busy_us;
        l->hstep = 4;
        break;
    case 4:                                     /* servo settled, then the reply ready (S8) */
        if (l->now < l->t_hstep + l->p.homing_ref_us || l->moving) break;
        if (l->hmask & 0x08) {
            l->m0 = l->p.home_pos;
            l->t_m0 = l->now;
        }
        l->rstate = LSTD_READY;                 /* without looking at the previous state (§ 2.6) */
        l->rtype = 0x10;
        l->t_rstate = l->now;
        l->hstep = -1;
        break;
    default:
        break;
    }
}

/* ─────────────────────────── background loop ─────────────────────────── */

static void pass(lstd_t *l)
{
    if (!running(l) || l->now < l->busy_until) return;
    tx_task(l);
    if (l->q_n && l->now >= l->q_t[0] + l->p.loop_us) {
        uint32_t off = l->q_off[0];
        l->q_n--;
        memmove(l->q_off, l->q_off + 1, l->q_n * sizeof l->q_off[0]);
        memmove(l->q_t, l->q_t + 1, l->q_n * sizeof l->q_t[0]);
        dispatch(l, off);
        if (!running(l) || l->now < l->busy_until) return;
    }
    continuation(l);
    homing_task(l);
}

static void settle(lstd_t *l)
{
    for (int i = 0; i < 12; i++) pass(l);
}

/* The startup sequencer: handshake and putting into service. */
static void sequencer(lstd_t *l)
{
    switch (l->hs) {
    case 0:
        if (l->now >= l->t_power + l->p.boot_us) l->hs = 1;
        break;
    case 1:                                     /* waits for BODY_CS high, raises LENS_CS (§ 2.8) */
        if (l->body_cs) {
            set_lens_cs(l, true);
            l->t_hs = l->now;
            l->hs = 2;
        }
        break;
    case 2:
        if (l->now >= l->t_hs + l->p.hs_us) l->hs = 3;
        break;
    case 3:                                     /* BODY_CS low -> reception armed, LENS_CS low */
        if (!l->body_cs) {
            l->link = true;
            l->dma = l->off = 0;
            set_lens_cs(l, false);
            l->t_link = l->now;
            l->hs = 4;
        }
        break;
    default:
        break;
    }
    if (l->link && !l->in_service && l->now >= l->t_link + l->p.service_us) l->in_service = true;
}

static void fire_due(lstd_t *l)
{
    if (!running(l)) return;
    sequencer(l);
    if (l->tx_state == 1 && l->now >= t_byte_end(l)) {
        l->tx_state = 2;
        tx_byte(l);
    } else if (l->tx_state == 2 && l->now >= t_byte_end(l)) {
        tx_byte(l);
    }
    if (l->arm05 && l->now >= l->t_q05) isr05(l);
    if (l->arm06 && l->now >= l->t_q06) isr06(l);
    if (l->p.frame_period_us && l->link && l->now >= l->t_frame) {
        l->t_frame = l->now + l->p.frame_period_us;
        frame_tick(l);
    }
    if (t_arrival(l) <= l->now) {
        freeze(l);
        l->moving = false;
    }
}

/* ─────────────────────────── API ─────────────────────────── */

uint64_t lstd_next_event(const lstd_t *l)
{
    uint64_t t = UINT64_MAX;
#define CAND(x) do { uint64_t c_ = (x); if (c_ > l->now && c_ < t) t = c_; } while (0)
#define CAND_DUE(x) do { uint64_t c_ = (x); if (c_ < t) t = c_ < l->now ? l->now : c_; } while (0)
    if (!running(l)) return t;
    if (l->hs == 0) CAND(l->t_power + l->p.boot_us);
    if (l->hs == 2) CAND(l->t_hs + l->p.hs_us);
    if (l->link && !l->in_service) CAND(l->t_link + l->p.service_us);
    if (l->tx_state == 1 || l->tx_state == 2) CAND_DUE(t_byte_end(l));
    if (l->arm05) CAND_DUE(l->t_q05);
    if (l->arm06) CAND_DUE(l->t_q06);
    if (l->p.frame_period_us && l->link) CAND_DUE(l->t_frame);
    CAND_DUE(t_arrival(l));
    CAND(l->busy_until);
    CAND(t_tx_start(l));
    if (l->tx_state == 3) CAND(t_lens_cs_fall(l));
    if (l->q_n) CAND(l->q_t[0] + l->p.loop_us);
    if (l->rstate == LSTD_READY) CAND(l->t_rstate + l->p.defer_us);
    if (l->rstate == LSTD_WAIT && l->rtype == 0x1B && l->p.iris_1b_us != UINT64_MAX) CAND(l->t_rstate + l->p.iris_1b_us);
    if (l->hstep == 4) CAND(l->t_hstep + l->p.homing_ref_us);
#undef CAND
#undef CAND_DUE
    return t;
}

void lstd_advance(lstd_t *l, uint64_t t)
{
    for (;;) {
        uint64_t te = lstd_next_event(l);
        if (te > t || te == UINT64_MAX) break;
        l->now = te;
        fire_due(l);
        settle(l);
        sequencer(l);
    }
    if (t > l->now) l->now = t;
}

/* All the state between `powered` and the outputs is 0 at startup: the lens zeroes its RAM (static analysis); the
 * non-zero values are set here (§ 2.1, § 2.5). BODY_CS is an input: its level stays. */
static void reset_ram(lstd_t *l)
{
    bool body = l->body_cs;
    memset((char *)l + offsetof(lstd_t, powered), 0, offsetof(lstd_t, out) - offsetof(lstd_t, powered));
    l->body_cs = body;
    l->t_body_cs = l->t_lens_cs = l->now;
    l->phase = LSTD_INIT;                       /* init phase, free state (§ 2.1) */
    l->rstate = LSTD_FREE;
    l->seq = 0xFFFF;                            /* § 2.5 */
    l->hstep = -1;
    job_rest(l);
    l->pend = -1;
    l->tx = -1;
    l->m0 = l->p.initial_position;
    l->t_m0 = l->now;
}

void lstd_init(lstd_t *l, const lstd_params_t *p)
{
    memset(l, 0, sizeof *l);
    l->p = *p;
    reset_ram(l);
}

void lstd_power(lstd_t *l, uint64_t t, bool on)
{
    lstd_advance(l, t);
    if (on && !l->powered) {
        reset_ram(l);
        l->powered = true;
        l->t_power = t;
        l->t_frame = t;
    } else if (!on && l->powered) {
        set_lens_cs(l, false);
        l->powered = false;
    }
    sequencer(l);
    settle(l);
}

void lstd_start_powered(lstd_t *l, uint64_t t, bool flow, const uint8_t grant[16])
{
    lstd_advance(l, t);
    reset_ram(l);
    l->powered = true;
    l->t_power = t;
    l->t_frame = t;
    l->hs = 4;
    l->link = true;
    l->t_link = t;
    l->in_service = true;
    l->referenced = true;                       /* a homing took place */
    if (flow) {
        uint8_t r[17] = {0x0A};
        for (int i = 1; i < 17; i++) r[i] = MASK0A[i] & grant[i - 1];
        layout(l, r);
        l->phase = LSTD_FLOW;
    }
}

void lstd_body_cs(lstd_t *l, uint64_t t, bool high)
{
    lstd_advance(l, t);
    if (l->body_cs != high) {
        l->body_cs = high;
        l->t_body_cs = l->now;
        if (running(l) && l->link) {
            if (high) {
                l->rx_open = true;              /* rising edge: opens the slot (§ 2.8) */
            } else if (l->rx_open) {            /* falling edge: closes it */
                uint16_t len = (uint16_t)(l->ring[l->off + 1] | l->ring[l->off + 2] << 8);
                l->rx_open = false;
                if (l->q_n == LSTD_RX_SLOTS) {
                    out_of_model(l, "eight received frames pending: the reused slot is not established");
                } else if (len & 0x8000) {
                    out_of_model(l, "negative length: the write would restart before the ring buffer");
                } else {
                    l->q_off[l->q_n] = l->off;
                    l->q_t[l->q_n] = l->now;
                    l->q_n++;
                    l->off += len;
                    if (l->off <= LSTD_RING && LSTD_RING - l->off < 501) l->off = 0;   /* § 2.8 */
                    l->dma = l->off;            /* writing resumes here */
                }
            }
        }
    }
    sequencer(l);
    settle(l);
}

void lstd_byte(lstd_t *l, uint64_t t, uint8_t b)
{
    lstd_advance(l, t);
    if (running(l) && l->link) {                /* the byte is written, BODY_CS high or low */
        if (l->dma >= LSTD_RING) out_of_model(l, "write beyond the receive ring buffer [I]");
        else l->ring[l->dma++] = b;
    }
    settle(l);
}

void lstd_vd(lstd_t *l, uint64_t t)             /* the VD edge: the frame interrupt (§ 2.5) */
{
    lstd_advance(l, t);
    frame_tick(l);
    settle(l);
}

bool lstd_out(lstd_t *l, lstd_out_t *o)
{
    if (l->out_n == 0) return false;
    *o = l->out[l->out_head];
    l->out_head = (l->out_head + 1) % LSTD_OUT_CAP;
    l->out_n--;
    return true;
}

bool lstd_blocked(const lstd_t *l) { return l->blocked; }
bool lstd_out_of_model(const lstd_t *l) { return l->oom; }
uint32_t lstd_unmodelled(const lstd_t *l, uint8_t type) { return l->unmodelled[type]; }
int32_t lstd_position(const lstd_t *l) { return (int32_t)mech(l); }
