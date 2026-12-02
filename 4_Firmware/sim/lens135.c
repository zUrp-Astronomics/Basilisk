/* The fake Samyang AF 135 (interface and parameters: lens135.h), each mechanism cited to its source. Compiled into
 * test_lens135, replay and the firmware benches on the fake 135 (lens_sim_135.c).
 *
 * Sources: 7_Docs/E-Mount/samyang.md and protocol.md; the traces of a real AF 135 with firmware 1.05
 * (4_Firmware/traces); the static analysis of firmware 1.06 that samyang.md labels as such (samyang.md § 0;
 * 7_Docs/E-Mount/provenance.md, "Evidence is scoped").
 *
 * Citations: "samyang.md § n", "protocol.md § n" = section of 7_Docs/E-Mount/; "full:n", "dump05:n"… =
 * line of 4_Firmware/traces/sy135-2026-09-20-*.txt, frozen captured data; "traces/<file> line n" = published capture
 * in 7_Docs/E-Mount/traces/. What only the static analysis of firmware 1.06 establishes, and samyang.md does not
 * publish, is said as such ("static analysis"), without a reference. When a trace and the analysis disagree, the
 * trace wins: the traced lens runs 1.05 (samyang.md § 0).
 *
 * The model follows the lens as samyang.md § 2 describes it: a background loop that makes passes, and
 * interrupts (VD, slots, motor, fork, UART). A pass does, in this order (static analysis):
 * reception and dispatcher, handshake, 0x05/0x06 transmission, iris processing, frame processing, 0x40 reply
 * task, 0x0A task, Custom switch, transmit task.
 *
 * Declared simplifications (what the model does not follow, and why that has no effect on what it
 * asserts, or what one must know when using it):
 *   S1 — a single loop latency (loop_us), between the end of a frame and its processing; the
 *        other tasks of the background loop act with no delay. The duration of a pass cannot be
 *        read from the code (static analysis; samyang.md § 2.5: the traced delays).
 *   S2 — the focus motor runs at constant speed, slow or fast (double), with no ramp or profile
 *        (samyang.md § 3.1). A new target during a move is taken at the next VD edge, reversal
 *        included (the lens brakes then restarts: static analysis).
 *   S3 — "at rest" means: not moving, not armed, not requested.
 *   S4 — the iris is an abstract motor: a move starts at the next VD edge and lasts iris_move_us;
 *        its position is not tracked. A new aperture setpoint (0x03, offsets 3-4) moves it if it
 *        differs from the previous one (the lens compares step indexes, samyang.md § 4.9).
 *        The iris fork is out of its notch at the first homing test, and found at the end of the
 *        search (iris_search_us): no iris failure outside a fault.
 *   S5 — the focus fork is a mechanical threshold with hysteresis (fork_low going down,
 *        fork_high going up); no mechanical end stop (samyang.md § 4.3: no end-stop zone).
 *   S6 — the 0x1D is modelled only in unit 0 (steps), absolute or relative without amplitude, bits 3, 6
 *        and 7 at zero, at the slow speed (samyang.md § 4.2: its speed comes from the 0x03 and the body's
 *        profile); the target is the value, without the 3-to-5-step compensation of bits 6-7 at 00
 *        (samyang.md § 4.2). Units 2 and 3 and the other bits are counted unmodelled.
 *   S7 — the lens's physical inputs are modelled only as far as S12 to S15 say: the limits
 *        selector is not (limits at their startup values, samyang.md § 4.3), nor the switch's 'W'
 *        notifications. The barrel button, pressed by the test (l135_inputs_t), has a single
 *        effect, bit 3 of offset 64 of the 0x05 set while it is held (traces/195_samyang.txt lines 865 and 875,
 *        00 -> 08 on press, 08 -> 00 on release); what it changes in the lens (the astro mode of a homing,
 *        samyang.md § 5.6) is not modelled: the mode is 0 or 1.
 *        Of the body profiles set by the 0x01 and the 0x08 (samyang.md § 5.3), only the switch forcing
 *        is (S14): the "a6000" (a 0x01 at FF 7F 00) and "a7r4" (FF EF FF) profiles are held at 0, which
 *        the board does not change (its 0x01 carries FF 01 00).
 *   S8 — the wait of about 10 ms in the 0x10 handler (samyang.md § 3.1) blocks the background loop; homing
 *        is started at the beginning of the wait, with no observable effect since no pass runs
 *        meanwhile. The 300 ms pause of a homing abort (samyang.md § 3.1) likewise blocks the
 *        loop from the next pass on.
 *   S9 — ticks (samyang.md § 8.1: about 1.003 ms) are not modelled: "more than N ms" means
 *        more than N ms.
 *   S10 — in service mode, transmission waits a little before each byte (samyang.md § 6.5):
 *        duration not established [ASSUMED], unmodelled.
 *   S11 — only the 1D and 1C acknowledgements of the 0x06 are modelled (emit_06): as focus commands
 *        the board sends only 0x1D and 0x1C (its send allowlist, bench_core.c), never 0x1F, 0x22,
 *        0x2E or 0x3C; their acknowledgements therefore cannot be pending. At most two acknowledgements
 *        follow a 0x06: the lens's limit of three is not observable in this model, and it is
 *        not coded. For the record, the exact rule (samyang.md § 4.4): at most three
 *        acknowledgements after the 0x06; a 1C or a 3C beyond that waits for the next frame; a fourth
 *        among 1D, 1F, 22 and 2E is lost.
 *   S12 — offset 60 of the 0x05, 00 at startup and in the template (dump05:7): set to 01 or FF by a ring
 *        edge, in that edge's direction (counter + 1 -> 01, - 1 -> FF), if the current switch position
 *        is configured AF (S14); cleared by every 0x04 received; published as it stands when the 0x05 is
 *        built, in slot 0 (samyang.md § 5.4, the offset 60 table; § 2.4).
 *        The ring counter advances on every edge, in every position; only native aperture reads it
 *        (S15, samyang.md § 5.5).
 *        Left out: ring focusing (samyang.md § 5.4), set by a 0x04 without the body's AF bit: there the
 *        lens focuses from the ring and the model does nothing of it — the 0x04 still clears offset 60
 *        as with the bit, and an edge does not move the motor; the board, which drops the bit in the focus
 *        role, then does not read offset 60; the counter reset at the first 0x04 with the bit after a 0x04
 *        without it, which entering native aperture redoes (S15); the writes of astro mode, unmodelled (S7).
 *   S13 — the Custom switch configuration (l->custom: high << 4 | low, each position 0 APERTURE, 1 AF,
 *        2 MF; factory 0x10; samyang.md § 5.2). 'P' 0x38 stores it if v = d - 0x30 has both nibbles below 3,
 *        and sets it in RAM too (S14), otherwise nothing; its reply is the echo, data at zero (samyang.md
 *        § 6.3). 'P' 0xFA, except 0x53, returns it in data byte 7; the first seven are other settings of the
 *        same page, 0 from the factory, changed only by 'P' 0x11 and 'P' 0x31 to 0x37, outside the allowlist
 *        (samyang.md § 6.3). The flash and its RAM copy, reloaded at startup (samyang.md § 5.2), are always
 *        equal here: a single field, outside the RAM cleared at power-on (reset_ram). Left out: the RAM
 *        effects of the "JIG" branch of 'P' 0xFA, which nothing emitted reads in this model; 'P' 0xFA with
 *        0x53 (the MTF flag), outside the allowlist (samyang.md § 6.3).
 *   S14 — the Custom switch. Its position is a test input (l135_inputs_t.m2: set at M2, the low
 *        position). The configuration of each position, in RAM (pos_up for M1, pos_dn for M2), is reloaded
 *        from flash at power-on (samyang.md § 5.2).
 *        The forcing, at each pass of the background loop (samyang.md § 5.2, § 5.3): once a 0x08 is
 *        received, in normal mode (mode = 1, set by homing), if the last 0x08 carried neither bit 0x02 nor
 *        bit 0x04, or if the 0x01 flag is set, M1 = AF and M2 = MF, in RAM only. The flag is set by a 0x01
 *        carrying FF 01 00 at offsets 6-8, cleared by a 0x08 with bit 0x04 of offset 0. The forcing
 *        overwrites the RAM: clearing the flag afterwards does not restore the flash configuration, only a
 *        power-off reloads it.
 *        Offset 62 of the 0x05, bit 1 (samyang.md § 5.2): in normal mode, set if the current position is
 *        configured MF, cleared in AF or APERTURE; cleared outside normal mode; unchanged before the first
 *        0x08. At startup, 01, positions still at 0 (static analysis): the template (dump05:7).
 *        Left out: the barrel button, which would set bit 1 at startup if held (samyang.md § 5.2).
 *   S15 — native aperture (samyang.md § 5.5), on each 0x03 received. The mode: in normal mode, current
 *        position configured APERTURE and the body's AF bit set (offset 3 of the last 0x04, taken as set
 *        before any 0x04). Entering the mode arms the resynchronisation. While it is pending, a 0x03 without
 *        bit 0x10 of offset 12 stores its setpoint (offsets 3-4) in a history of four; if fewer than 3
 *        numbers separate it from the last 0x03 with bit 0x10, or if history entries 3 and 4 differ, the
 *        0x03 stops there: no ring, no iris; otherwise the index starts from the setpoint (the first table
 *        entry that reaches it, clamped to 0 and 132). A 0x03 with bit 0x10 records its number and makes
 *        entries 3 and 4 unequal.
 *        In the mode: the ring counter is reset to 0 on the first pass, then the index advances by the ring
 *        step (while the reference is 0, nothing outside multiples of 3; otherwise the whole gap since the
 *        previous call), clamped to 0-132; offsets 17-18 = the table at the index, offset 19 bit 0 set.
 *        Table 0: 23 aperture codes, each six times (ap_table); table 1 (bit 3 of offset 12 of the 0x03),
 *        which the board never requests, puts the model out of model. The published value does not reach
 *        the iris outside the "a6000" profile, held at 0 (S7); the iris follows the 0x03 setpoint (S4).
 *        Outside the mode: the first 0x03 keeps the publication, the next one clears it.
 *        Left out, having no effect on what is emitted: the counter reset on exit and the entry reset by
 *        homing, which the reset on entry redoes before any counter read; the iris setpoint zeroed during
 *        the wait and set at the first opening by homing, details of the abstract iris (S4); the ring
 *        counter bound, which no bench approaches. */
#include "lens135.h"

#include <stdlib.h>
#include <string.h>

#include "sources135.h"

#define MS 1000u

/* Values published by samyang.md (positions in steps, samyang.md § 3.2, § 4.3, § 4.8) */
#define POS_LIMIT_HIGH 30988    /* high software limit, at startup */
#define POS_LIMIT_LOW  13723    /* low software limit, at startup */
#define POS_THRESH_HI  29988    /* threshold of bit 3 of offset 0 of the 0x06 */
#define POS_THRESH_LO  14623    /* threshold of bit 4; also the end-of-homing position in service mode */
#define POS_REST       16384    /* the end-of-homing position outside service mode */
#define HOME_CLIMB     1600     /* the homing climb when started from the low side of the fork (samyang.md § 3.1) */
#define SPEED_SLOW     1u       /* motor speed, as a multiple of steps_per_s: that of 'F' FB (samyang.md § 3.1) */
#define SPEED_FAST     2u       /* double: the homing reference moves */
#define SLOT_US(hz)    (1000000u / ((hz) * 8u))   /* one slot: an eighth of the frame (samyang.md § 2.4) */
#define CFG_APERTURE   0u       /* configuration of a switch position (samyang.md § 5.2, S14) */
#define CFG_AF         1u
#define CFG_MF         2u
#define AP_LAST        132      /* the last index of table 0: 133 steps (samyang.md § 5.5, S15) */
#define AP_F2          (256 * (2 + 16))   /* f/2: 256 × (Av + 16), Av = 2 (protocol.md § 8.1) */

/* ── Length consumed per type (protocol.md § 4.1; 0x4B and 0x4C: samyang.md § 2.6). 0 = no
 *    size: the dispatcher loops in place (samyang.md § 2.6). The table covers 0x01-0x4C. ── */
static const uint16_t RX_LEN[0x4D] = {
    [0x01] = 33, [0x03] = 21, [0x04] = 14, [0x07] = 2, [0x08] = 9, [0x09] = 5, [0x0A] = 17,
    [0x0B] = 3, [0x0C] = 2, [0x0D] = 2, [0x10] = 2, [0x14] = 16, [0x15] = 1032, [0x16] = 2,
    [0x19] = 2, [0x1B] = 6, [0x1C] = 1, [0x1D] = 5, [0x1E] = 5, [0x1F] = 14, [0x22] = 3,
    [0x26] = 2, [0x28] = 2, [0x2E] = 3, [0x2F] = 3, [0x34] = 24, [0x35] = 2, [0x3A] = 24,
    [0x3B] = 8, [0x3C] = 8, [0x3D] = 24, [0x3E] = 9, [0x3F] = 2, [0x40] = 19, [0x4B] = 3,
    [0x4C] = 8,
};

/* The board's mask (0x0A of full:38): the only layout whose content the traces
 * give (0x05 of dump05:7, 0x06 of dump05:11). */
static const uint8_t TRACED_MASK[16] = {0xFF, 0x7F, 0, 0, 0, 0, 0, 0, 0x3F, 0, 0, 0, 0, 0, 0, 0};

/* ─────────────────────────── parameters ─────────────────────────── */

void l135_params_default(l135_params_t *p)
{
    memset(p, 0, sizeof *p);
    /* Not readable from the code (S1). The fastest init reply arrives
     * 5 ms after its request (samyang.md § 2.5: full:8-9, full:20-21, full:22-23, full:24-25), transmission and
     * board latency included: that is the measured value, hence an upper bound. No trace bounds it
     * from below: a 0x06 processed one VD frame later carries the same sequence (the VD
     * increments it in stream, protocol.md § 3.4), full:71-73 does not tell them apart. */
    p->loop_us = 5000;
    p->boot_us = 20 * MS;          /* about 20 ms between power-on and the loop (samyang.md § 2.2) */
    p->byte_us = 13;               /* 10 bits at 750,000 baud (protocol.md § 1.2, § 2) = 13.3 µs */
    p->lens_cs_tail_us = 200;      /* "waits more than 200 µs" (samyang.md § 2.5) */
    p->hs_us = 1 * MS;             /* "more than one millisecond" (protocol.md § 2) */
    p->busy_0x10_us = 10 * MS;     /* "waits about 10 ms in a loop" (samyang.md § 3.1) */
    p->abort_pause_us = 300 * MS;  /* samyang.md § 3.1 */
    p->reply40_us = 50 * MS;       /* "at least 50 ms after the command" (samyang.md § 6.1) */
    p->wait_0a_us = 200 * MS;      /* "at most 200 ms" (samyang.md § 2.3) */
    p->stop_1c_us = 1200 * MS;     /* "beyond 1.2 s" (samyang.md § 4.5) */
    p->step_us = 1500 * MS;        /* 1.5 s per step (samyang.md § 3.1) */
    p->iris_search_max_us = 3000 * MS; /* "3 s for the search" (samyang.md § 3.1) */
    p->homing_pause_us = 5 * MS;   /* the pause at the head of three homing steps (samyang.md § 3.1) */
    /* 'F' FB from 14555 to 17651: 3096 steps, reply 303 ms after the
     * command (astro:19, astro:25, astro:32). The ramp and the wait for the VD are neglected (S2). */
    p->steps_per_s = 3096u * 1000u / 303u;
    /* Iris: no trace gives the duration of an iris move. Values chosen so that the model's
     * full homing falls within the traced interval, 527 to 757 ms (samyang.md § 3.1: full:27-35,
     * reboots:332-333, reboots:854-855, astro:241-251). Parameters with no other source. */
    p->iris_move_us = 50 * MS;
    p->iris_search_us = 50 * MS;
    /* The focus fork: 'H' notifications (going down) at 14834 and 14837
     * (astro:323, astro:403), 'L' (going up) at 14901 (astro:28). */
    p->fork_low = 14835;
    p->fork_high = 14901;
    /* The position homing assigns to the falling edge of the fork: the lens computes it from a correction
     * read from its non-volatile memory, unknown (samyang.md § 3.1). Set where the traced 'H' show it. */
    p->home_edge = 14835;
    p->initial_position = 14623;   /* rest after homing in service mode, full:34, dump05:11 */
    /* The input line of handshake step 3: contact not established (protocol.md § 2, [ASSUMED]). Read high,
     * for want of better: it is the only value that lets the handshake complete. */
    p->hs_in_high = true;
}

/* ─────────────────────────── outputs and signals ─────────────────────────── */

static void out_push(l135_t *l, l135_out_kind_t kind, uint8_t v)
{
    if (l->out_n == L135_OUT_CAP) {       /* the bench does not drain the outputs: a bench defect */
        l->oom = true;
        l->oom_why = "output queue full (the bench does not drain it)";
        return;
    }
    l->out[(l->out_head + l->out_n) % L135_OUT_CAP] = (l135_out_t){l->now, kind, v};
    l->out_n++;
}

static void set_lens_cs(l135_t *l, bool high)
{
    if (l->lens_cs == high) return;
    l->lens_cs = high;
    out_push(l, L135_OUT_LENS_CS, high ? 1 : 0);
}

static void unmodelled(l135_t *l, uint8_t type, const char *why)
{
    l->unmodelled[type]++;
    l->unmodelled_why = why;
}

static void out_of_model(l135_t *l, const char *why)
{
    l->oom = true;
    l->oom_why = why;
}

/* ─────────────────────────── focus motor ─────────────────────────── */

static uint32_t speed_steps_per_s(const l135_t *l, uint32_t speed)
{
    uint32_t v = l->p.steps_per_s * speed;
    return v ? v : 1;
}

/* Mechanical position at the current instant. During a move, `target` is the mechanical target. */
static int64_t mech(const l135_t *l)
{
    uint64_t dist, span;
    if (!l->moving || l->f.frozen_position) return l->m0;
    span = (uint64_t)(l->dir > 0 ? l->target - l->m0 : l->m0 - l->target);
    dist = (l->now - l->t_m0) * speed_steps_per_s(l, l->speed) / 1000000u;
    if (dist > span) dist = span;
    return l->m0 + l->dir * (int64_t)dist;
}

static int32_t published(const l135_t *l) { return (int32_t)(mech(l) + l->k); }

static void freeze(l135_t *l)
{
    l->m0 = mech(l);
    l->t_m0 = l->now;
}

static void set_counter(l135_t *l, int32_t c)   /* the published position becomes c */
{
    l->k = c - (int32_t)mech(l);
}

static bool focus_idle(const l135_t *l) { return !l->moving && !l->armed && l->pending == 0; } /* S3 */

/* Requests a move to `target`, without clamping it. */
static void focus_goto(l135_t *l, int32_t target, uint32_t speed)
{
    if (l->moving || target != published(l)) {
        l->pending = 1;
        l->pend_target = target;
        l->pend_speed = speed;
    }
}

static int32_t clamp_soft(int32_t c)   /* the software limits (samyang.md § 4.3) */
{
    return c > POS_LIMIT_HIGH ? POS_LIMIT_HIGH : c < POS_LIMIT_LOW ? POS_LIMIT_LOW : c;
}

/* Clamps the target to the software limits, silently (samyang.md § 4.3). A clamped target equal to the position
 * does nothing: the job finds the motor at rest (samyang.md § 4.3, per the analysis of the 135). */
static void focus_goto_clamped(l135_t *l, int32_t target, uint32_t speed)
{
    int32_t c = clamp_soft(target);
    if (!l->moving && c == published(l)) return;
    focus_goto(l, c, speed);
}

static void focus_stop_request(l135_t *l)
{
    l->pending = 2;
}

/* Planner, in frame processing: arms the requested move for the next VD edge, or stops the
 * motor (S2: no ramp). */
static void planner(l135_t *l)
{
    if (l->pending == 1) {
        l->armed = true;
        l->armed_target = l->pend_target;
        l->armed_speed = l->pend_speed;
    } else if (l->pending == 2 && l->moving) {
        freeze(l);
        l->moving = false;
    }
    l->pending = 0;
}

/* VD edge: an armed move starts here, and nowhere else (samyang.md § 2.4). */
static void vd_focus(l135_t *l)
{
    int64_t m, tm;
    if (!l->armed) return;
    l->armed = false;
    freeze(l);
    m = l->m0;
    tm = (int64_t)l->armed_target - l->k;
    if (tm == m) {                 /* nothing to do */
        l->moving = false;
        return;
    }
    l->moving = true;
    l->dir = tm > m ? 1 : -1;
    l->target = (int32_t)tm;
    l->speed = l->armed_speed;
}

/* ─────────────────────────── transmission ─────────────────────────── */

static uint8_t tx_class(uint8_t type)    /* samyang.md § 2.5, protocol.md § 3.3 */
{
    switch (type) {
    case 0x05: return 1;
    case 0x06: return 1;
    case 0x1D: return 1;
    case 0x17: return 3;                  /* protocol.md § 7.16 */
    default:   return 2;                  /* replies: class 02, as every traced reply (full:9-43) */
    }
}

/* Message of type `type` as the transmit buffer holds it at this instant; returns its length. */
static size_t tx_msg(l135_t *l, uint8_t type, uint8_t *out, size_t cap)
{
    static const uint8_t NAME_135[] = {                /* samyang.md § 1.1, § 1.3; traces/firmware2_ring.txt lines 17-18 */
        0x00, 'S', 'A', 'M', 'Y', 'A', 'N', 'G', ' ', 'A', 'F', ' ', '1', '3', '5', 'm', 'm', ' ', 'F', '1', '.', '8'};
    size_t n;
    int32_t pos;
    switch (type) {
    case 0x01: return sources135_msg(SRC_R01, out, cap);
    case 0x07: return sources135_msg(SRC_R07, out, cap);
    case 0x08: return sources135_msg(SRC_R08, out, cap);
    case 0x09: return sources135_msg(SRC_R09, out, cap);
    case 0x0D: return sources135_msg(SRC_R0D, out, cap);
    case 0x10: return sources135_msg(SRC_R10, out, cap);     /* always 10 00 (samyang.md § 1.3, § 3.1) */
    case 0x0A:                            /* echo: bytes 1 to 16 of the request (samyang.md § 2.3) */
        memcpy(out, l->req0a, 17);
        return 17;
    case 0x0B:                            /* 0B <offset 0 of the request> 00 (samyang.md § 1.3) */
        n = sources135_msg(SRC_R0B, out, cap);
        out[1] = l->buf0b;
        return n;
    case 0x17:                            /* 3 bytes (protocol.md § 4.2); the last two are not published
                                           * (taken from the firmware, meaning unknown): zero */
        out[0] = 0x17; out[1] = 0x00; out[2] = 0x00;
        return 3;
    case 0x1C: out[0] = 0x1C; out[1] = 0x00; return 2;   /* samyang.md § 4.4 */
    case 0x1D: out[0] = 0x1D; out[1] = 0x00; return 2;   /* samyang.md § 4.4 */
    case 0x3F:                            /* 66 bytes, the name then zeros (samyang.md § 1.3) */
        memset(out, 0, 66);
        out[0] = 0x3F;
        memcpy(out + 1, NAME_135, sizeof NAME_135);
        return 66;
    case 0x40: memcpy(out, l->buf40, 19); return 19;
    case 0x05:                            /* dump05:7, and the fields the model varies */
        n = sources135_msg(SRC_T05, out, cap);
        if (l->in.button) out[65] |= 0x08;   /* offset 64, bit 3 (S7); out[k] holds offset k-1 */
        out[61] = l->o60;                    /* offset 60, its current value (S12) */
        out[18] = (uint8_t)l->ap_pub;        /* offsets 17-18 and 19 bit 0: native aperture (S15) */
        out[19] = (uint8_t)(l->ap_pub >> 8);
        out[20] = (uint8_t)((out[20] & ~0x01) | (l->ap_valid ? 0x01 : 0));
        out[63] = (uint8_t)((out[63] & ~0x02) | (l->sw_mf ? 0x02 : 0));   /* offset 62, bit 1 (S14) */
        return n;
    case 0x06:
        /* samyang.md § 4.8. One source per bit (out[k] holds offset k-1):
         *   out[1], offset 0: bits 0-2 = 2; bits 3 to 6, computed fields: bit 3 position >= 29988, bit 4
         *     position <= 14623, bit 5 position >= high limit, bit 6 position <= low limit; bit 7,
         *     dump05:11 (0): samyang.md does not describe it.
         *   out[2], offset 1: bits 1-2, computed field, the direction of change of the position between two 0x06
         *     (2 if it rose, 4 if it fell, 0 if it is equal or if no 0x06 has been built
         *     yet); bits 0 and 3 to 7, dump05:11 (0): samyang.md does not describe them.
         *   out[3-4], offsets 2-3: the position, computed field.
         *   out[0] and out[5-39]: dump05:11 as is; they do not follow the state.
         * At rest at 14623, the computation gives back the trace: 06 12 00 1F 39 (dump05:11). */
        n = sources135_msg(SRC_T06, out, cap);
        pos = published(l);
        out[1] = (uint8_t)((out[1] & 0x80) | 0x02);                          /* bit 7 traced; bits 0-2 = 2 */
        if (pos >= POS_THRESH_HI)  out[1] |= 0x08;
        if (pos <= POS_THRESH_LO)  out[1] |= 0x10;
        if (pos >= POS_LIMIT_HIGH) out[1] |= 0x20;
        if (pos <= POS_LIMIT_LOW)  out[1] |= 0x40;
        out[2] = (uint8_t)(out[2] & ~0x06);                                  /* bits 0, 3-7 traced; 1-2 computed */
        if (l->published_prev != 0 && pos > l->published_prev) out[2] |= 0x02;
        if (l->published_prev != 0 && pos < l->published_prev) out[2] |= 0x04;
        l->published_prev = pos;
        out[3] = (uint8_t)pos;
        out[4] = (uint8_t)(pos >> 8);
        return n;
    default:
        return 0;
    }
}

/* One frame: up to three messages, with the class of the first (samyang.md § 2.5). */
static void send_frame(l135_t *l, uint8_t a, uint8_t b, uint8_t c)
{
    uint8_t types[3] = {a, b, c};
    uint8_t frame[L135_TX_CAP];
    size_t len = 5, n;
    uint8_t cls = tx_class(a);
    uint16_t sum;
    if (l->lock) {                        /* lock set: the new frame is dropped (samyang.md § 2.5) */
        l->dropped++;
        return;
    }
    if (l->f.silent) {
        l->silenced++;
        return;
    }
    if (cls != 1) {                       /* class 2/3: sequence 0, lock set (samyang.md § 2.5) */
        l->seq = 0;
        l->lock = true;
    }
    for (int i = 0; i < 3 && types[i]; i++) {
        n = tx_msg(l, types[i], frame + len, sizeof frame - len - 3);
        len += n;
    }
    len += 3;
    frame[0] = 0xF0;
    frame[1] = (uint8_t)len;
    frame[2] = (uint8_t)(len >> 8);
    frame[3] = cls;
    frame[4] = l->seq;
    sum = 0;
    for (size_t i = 1; i + 3 < len; i++) sum = (uint16_t)(sum + frame[i]);
    frame[len - 3] = (uint8_t)sum;
    frame[len - 2] = (uint8_t)(sum >> 8);
    frame[len - 1] = 0x55;
    if (cls != 1) {
        if (l->f.truncate_after && l->f.truncate_after < len) len = l->f.truncate_after;
        if (l->f.delay_us) l->tx_hold_until = l->now + l->f.delay_us;
    }
    if (l->txq_n + len > L135_TX_CAP) {
        out_of_model(l, "transmit queue full");
        return;
    }
    for (size_t i = 0; i < len; i++) l->txq[(l->txq_head + l->txq_n + i) % L135_TX_CAP] = frame[i];
    l->txq_n = (uint16_t)(l->txq_n + len);
    l->tx_state = 1;
}

/* The transmit task (samyang.md § 2.5): BODY_CS low, LENS_CS raised, the buffer, more than 200 µs, LENS_CS
 * lowered, lock cleared. One step per pass. */
static void tx_task(l135_t *l)
{
    switch (l->tx_state) {
    case 1:
        if (!l->body_cs && l->now >= l->tx_hold_until) l->tx_state = 2;
        break;
    case 2:
        set_lens_cs(l, true);
        if (!l->tx_isr) {
            l->tx_isr = true;
            l->t_next_byte = l->now + l->p.byte_us;
        }
        l->tx_state = 3;
        break;
    case 3:
        if (l->txq_n == 0 && !l->tx_isr) {
            l->t_tx = l->now;
            l->tx_state = 4;
        }
        break;
    case 4:
        if (l->now - l->t_tx > l->p.lens_cs_tail_us) {
            set_lens_cs(l, false);
            l->tx_state = 5;
        }
        break;
    case 5:
        l->lock = false;
        l->tx_state = 0;
        break;
    default:
        break;
    }
}

/* ─────────────────────────── stream ─────────────────────────── */

/* Lengths of the 0x05 and 0x06 recomputed at each 0x0A, from the mask (samyang.md § 2.3): the block sizes
 * of protocol.md § 7.5 and § 7.6, type byte included. */
static void layout(l135_t *l)
{
    static const uint8_t ADD05[3][8] = {
        {8, 1, 8, 3, 10, 0x1C, 2, 6},     /* mask byte 1: blocks 1 to 8 */
        {1, 2, 8, 6, 6, 6, 1, 6},         /* byte 2: blocks 9 to 16 */
        {3, 3, 0, 0, 0, 0, 0, 0},         /* byte 3: blocks 17 and 18 */
    };
    static const uint8_t ADD06[8] = {2, 0xB, 9, 4, 6, 7, 0x2D, 4};  /* byte 9: blocks 1 to 8 */
    uint16_t n05 = 1, n06 = 1;
    for (int o = 0; o < 3; o++)
        for (int b = 0; b < 8; b++)
            if (l->mask[o] & (1u << b)) n05 = (uint16_t)(n05 + ADD05[o][b]);
    for (int b = 0; b < 8; b++)
        if (l->mask[8] & (1u << b)) n06 = (uint16_t)(n06 + ADD06[b]);
    l->len05 = n05;
    l->len06 = n06;
    l->layout_traced = memcmp(l->mask, TRACED_MASK, 16) == 0;
}

static void emit_05(l135_t *l)
{
    if (!l->layout_traced) {              /* no trace gives the content of another layout */
        unmodelled(l, 0x05, "0x05 of a layout the traces do not show");
        return;
    }
    send_frame(l, 0x05, 0, 0);
}

/* The 0x06 then its acknowledgements, 1D first, then 1C; they follow the 0x06 in the same frame (samyang.md § 4.4).
 * Two acknowledgements at most: S11. */
static void emit_06(l135_t *l)
{
    uint8_t acks[2] = {0, 0};
    int n = 0;
    if (!l->layout_traced) {
        unmodelled(l, 0x06, "0x06 of a layout the traces do not show");
        return;
    }
    if (l->ack1d) { acks[n++] = 0x1D; l->ack1d = false; }
    if (l->ack1c) { acks[n++] = 0x1C; l->ack1c = false; }
    send_frame(l, 0x06, acks[0], acks[1]);
}

/* ─────────────────────────── homing (samyang.md § 3.1) ─────────────────────────── */

static void homing_start(l135_t *l)   /* bit 2: iris then focus; bit 3 alone: focus (samyang.md § 3.1) */
{
    if (l->msg10 & 0x04) l->homing = 1;
    else if (l->msg10 & 0x08) l->homing = 0x14;
    /* neither bit: nothing, and no reply will come */
}

static bool elapsed(const l135_t *l, uint64_t since, uint64_t us) { return l->now - since > us; }

static void iris_retry(l135_t *l)     /* an iris failure (samyang.md § 3.1) */
{
    if (!l->retry_iris) {
        l->retry_iris = true;
        l->homing = 0x14;             /* first failure: move on to focus homing */
    } else {
        l->busy_until = l->now + l->p.abort_pause_us;
        l->retry_iris = false;
        send_frame(l, 0x17, 0, 0);    /* 0x17; homing aborted without 10 00 */
        l->homing = 0;
    }
}

static void focus_retry(l135_t *l)    /* a focus failure (samyang.md § 3.1) */
{
    if (l->retry_focus) {
        l->busy_until = l->now + l->p.abort_pause_us;
        l->retry_focus = false;
        send_frame(l, 0x10, 0, 0);    /* second failure: 10 00 anyway */
        send_frame(l, 0x17, 0, 0);    /* then 0x17, lost if the 10 00 has not left (samyang.md § 3.1) */
        l->homing = 0;
    } else {
        l->retry_focus = true;
        l->homing = 1;                /* first failure: everything restarts, iris included */
    }
}

static void iris_move(l135_t *l) { l->iris_armed = true; }                 /* S4 */
static bool iris_idle(const l135_t *l) { return !l->iris_armed && !l->iris_moving; }

/* Steps 1 to 9, in iris processing. S4 for the iris fork. */
static void homing_iris(l135_t *l)
{
    switch (l->homing) {
    case 1:
        l->t_home = l->now;
        l->homing = 2;
        break;
    case 2:
        if (elapsed(l, l->t_home, l->p.homing_pause_us)) {
            l->mode = 1;              /* button not held (S7): normal mode */
            iris_move(l);             /* fork out of its notch */
            l->t_home = l->now;
            l->homing = 3;
        }
        break;
    case 3:
        if (!iris_idle(l)) {
            if (elapsed(l, l->t_home, l->p.step_us)) iris_retry(l);
        } else if (l->iris_tries < 4) {
            l->t_home = l->now;       /* fork read at 0: search */
            l->homing = 4;
            l->iris_tries = 0;
        } else {
            iris_retry(l);
        }
        break;
    case 4:
        l->t_iris_search = l->now;    /* search, started at once, without VD (samyang.md § 2.4) */
        l->t_home = l->now;
        l->homing = 5;
        break;
    case 5:
        if (l->now - l->t_iris_search < l->p.iris_search_us) {
            if (elapsed(l, l->t_home, l->p.iris_search_max_us)) iris_retry(l);
        } else {
            l->t_home = l->now;
            l->homing = 6;
        }
        break;
    case 6:
        if (elapsed(l, l->t_home, l->p.homing_pause_us)) {
            iris_move(l);             /* the rest aperture */
            l->t_home = l->now;
            l->homing = 9;
        }
        break;
    case 9:
        if (!iris_idle(l)) {
            if (elapsed(l, l->t_home, l->p.step_us)) iris_retry(l);
        } else {
            l->homing = (l->msg10 & 0x08) ? 0x14 : 0x1E;
        }
        break;
    default:
        break;
    }
}

/* Steps 0x14 to 0x1E, in frame processing (samyang.md § 3.1, the edge search). */
static void homing_focus(l135_t *l)
{
    switch (l->homing) {
    case 0x14:
        l->t_home = l->now;
        l->homing = 0x15;
        break;
    case 0x15:
        if (elapsed(l, l->t_home, l->p.homing_pause_us)) {
            if (l->pi) {              /* low side: assume the low limit, climb 1600 */
                set_counter(l, POS_LIMIT_LOW);
                focus_goto(l, POS_LIMIT_LOW + HOME_CLIMB, SPEED_FAST);
                l->homing = 0x16;
            } else {                  /* high side: assume the high limit, go down */
                set_counter(l, POS_LIMIT_HIGH);
                focus_goto(l, POS_LIMIT_LOW, SPEED_FAST);
                l->homing = 0x1B;
            }
            l->t_home = l->now;
        }
        break;
    case 0x16:
        if (!focus_idle(l)) {
            if (elapsed(l, l->t_home, l->p.step_us)) focus_retry(l);
        } else {
            l->homing = l->pi ? 0x15 : 0x17;
        }
        break;
    case 0x1B:
        if (!l->pi) {
            if (elapsed(l, l->t_home, l->p.step_us)) focus_retry(l);
        } else {
            focus_stop_request(l);
            l->homing = 0x15;
        }
        break;
    case 0x17:
        set_counter(l, POS_LIMIT_HIGH);
        focus_goto(l, POS_THRESH_LO, SPEED_SLOW);
        l->t_home = l->now;
        l->homing = 0x18;
        break;
    case 0x18:
        if (!l->pi) {
            if (elapsed(l, l->t_home, l->p.step_us)) focus_retry(l);
        } else {
            l->edge_home = l->edge;   /* the edge, taken by the fork interrupt */
            focus_stop_request(l);
            l->homing = 0x19;
        }
        break;
    case 0x19:
        if (!focus_idle(l)) {
            if (elapsed(l, l->t_home, l->p.step_us)) focus_retry(l);
        } else {                      /* the position is recomputed from the edge */
            set_counter(l, published(l) - l->edge_home + l->p.home_edge);
            if (l->mode == 1) focus_goto(l, l->service ? POS_THRESH_LO : POS_REST, SPEED_FAST);   /* samyang.md § 3.2 */
            l->homing = 0x1A;
        }
        break;
    case 0x1A:
        if (!focus_idle(l)) {
            if (elapsed(l, l->t_home, l->p.step_us)) focus_retry(l);
        } else {
            l->homing = 0x1E;
        }
        break;
    case 0x1E:                        /* the reply, always 10 00 (samyang.md § 3.1) */
        send_frame(l, 0x10, 0, 0);
        l->homing = 0;
        break;
    default:
        break;
    }
}

/* ─────────────────────────── focus jobs (samyang.md § 4) ─────────────────────────── */

static void job_1d(l135_t *l)         /* the 0x1D (samyang.md § 4.1, § 4.2), reduced by S6 */
{
    uint8_t flags = l->msg1d[4];
    int32_t value = (int32_t)(uint16_t)(l->msg1d[1] | l->msg1d[2] << 8);
    int32_t target;
    if (l->job1d == 2) {              /* when the motor stops: 1D 00 */
        if (focus_idle(l)) {
            l->ack1d = true;
            l->job1d = 0;
        }
        return;
    }
    if (l->job1d != 1) return;
    if ((flags & 3) == 1) {           /* unit 1 refused: 1D 00, no movement (samyang.md § 4.2) */
        l->job1d = 0;
        l->ack1d = true;
        return;
    }
    if ((flags & 3) != 0 || (flags & 0xC8) != 0 || ((flags & 4) && ((flags & 0x30) || l->msg1d[3]))) {
        unmodelled(l, 0x1D, "0x1D outside unit 0 without amplitude, bits 3, 6 and 7 zero (S6)");
        l->job1d = 0;
        return;
    }
    if (flags & 4) target = published(l) + (int16_t)value;   /* relative */
    else target = value;
    focus_goto_clamped(l, target, SPEED_SLOW);
    l->job1d = 2;
}

static void job_1c(l135_t *l)         /* the 0x1C (samyang.md § 4.5) */
{
    if (l->job1c == 1) {
        focus_stop_request(l);
        l->t1c = l->now;
        l->job1c = 2;
    } else if (l->job1c == 2) {
        if (focus_idle(l)) {
            l->ack1c = true;
            l->job1c = 0;
        } else if (elapsed(l, l->t1c, l->p.stop_1c_us)) {
            focus_stop_request(l);
            send_frame(l, 0x17, 0, 0);
            l->ack1c = true;
            l->job1c = 0;
        }
    }
}

/* Frame processing (samyang.md § 2.4): focus homing, 0x1D, 0x1C, planner. */
static void frame_processing(l135_t *l)
{
    homing_focus(l);
    job_1d(l);
    job_1c(l);
    planner(l);
}

/* ─────────────────────────── 0x40 channel (samyang.md § 6) ─────────────────────────── */

static void h40(l135_t *l, const uint8_t *m)
{
    uint8_t main = m[1], sub = m[2];
    int32_t target;
    bool served = (main == 'V' && sub == 0x00) ||
                  (main == 'F' && (sub == 0xFA || sub == 0xFB || sub == 0x32)) ||
                  (main == 'M' && (sub == 0x00 || sub == 0x31)) ||
                  (main == 'P' && (sub == 0x38 || (sub == 0xFA && m[3] != 0x53)));   /* S13 */
    if (!served) {
        unmodelled(l, 0x40, "0x40 subcommand outside the whitelist (spec § 7.1.3, ticket #336)");
        return;
    }
    l->buf40[0] = 0x40;               /* echo, data at zero (samyang.md § 6.1) */
    l->buf40[1] = main;
    l->buf40[2] = sub;
    memset(l->buf40 + 3, 0, 16);
    switch (main) {
    case 'F':
        if (sub == 0x32) {            /* focus homing only, no 0x40 reply; slots at 60 Hz (samyang.md § 6.3) */
            l->msg10 = (uint8_t)((l->msg10 & 0xF3) | 0x08);
            l->slot_us = SLOT_US(60u);
            homing_start(l);
            return;
        }
        if (sub == 0xFB) {            /* clamped move (samyang.md § 6.3) */
            target = m[3] | m[4] << 8;
            if (target < POS_LIMIT_LOW) target = POS_LIMIT_LOW;
            else if (target > POS_LIMIT_HIGH) target = POS_LIMIT_HIGH;
            focus_goto(l, target, SPEED_SLOW);
        } else {                      /* 'F' FA: the position at reception (samyang.md § 6.3) */
            target = published(l);
            l->buf40[3] = (uint8_t)target;
            l->buf40[4] = (uint8_t)(target >> 8);
        }
        l->wait40_focus = true;       /* reply after the motor stops (samyang.md § 6.1) */
        break;
    case 'M':                         /* service mode and notifications (samyang.md § 6.3, § 6.5); 26 (full:52-56) */
        if (sub == 0x31) l->notify_off = true;
        l->buf40[3] = 0x26;
        l->service = true;
        l->notify = true;
        break;
    case 'P':                         /* S13 */
        if (sub == 0x38) {            /* stored if each nibble is below 3, nothing otherwise (samyang.md § 6.3) */
            uint8_t v = (uint8_t)(m[3] - 0x30);
            if ((v >> 4) < 3 && (v & 0x0F) < 3) {
                l->custom = v;
                l->pos_up = v >> 4;   /* in RAM too (S14) */
                l->pos_dn = v & 0x0F;
            }
        } else {                      /* 'P' FA: data byte 7 (samyang.md § 6.3) */
            l->buf40[10] = l->custom;
        }
        break;
    case 'V':                         /* 01 05 (full:43); the static analysis of 1.06 says 01 06 (samyang.md § 1.1) */
        {
            uint8_t v[19];
            if (sources135_msg(SRC_R40_V, v, sizeof v) == 19) memcpy(l->buf40 + 3, v + 3, 16);
        }
        break;
    default:
        break;
    }
    l->reply40 = 1;
}

static void reply40_task(l135_t *l)   /* the deferred reply (samyang.md § 6.1) */
{
    if (l->reply40 == 1) {
        l->t40 = l->now;
        l->reply40 = 2;
    }
    if (l->reply40 == 2 && elapsed(l, l->t40, l->p.reply40_us)) {
        if (l->wait40_focus) {
            if (focus_idle(l)) {
                l->wait40_focus = false;
                l->reply40 = 3;
            }
        } else {
            l->reply40 = 3;
        }
    } else if (l->reply40 == 3) {
        send_frame(l, 0x40, 0, 0);
        l->reply40 = 0;
    }
}

/* ─────────────────────────── 0x0A (samyang.md § 2.3) ─────────────────────────── */

static void task_0a(l135_t *l)        /* the two steps of the 0x0A */
{
    if (l->step0a == 1) {
        if (l->slot != 1 && l->slot != 2) {
            l->step0a = 2;
            l->t0a = l->now;
            if (!iris_idle(l) || !focus_idle(l)) {
                l->job1d = 0;         /* 0x1D cancelled, no acknowledgement */
                focus_stop_request(l);
                l->iris_armed = false; /* iris stop (S4) */
                l->iris_moving = false;
            }
        }
    } else if (l->step0a == 2 && l->tx_state == 0) {
        if ((!iris_idle(l) || !focus_idle(l)) && !elapsed(l, l->t0a, l->p.wait_0a_us)) return;
        l->slots_on = false;
        l->flow = false;
        l->slot = 0;
        memcpy(l->mask, l->req0a + 1, 16);
        layout(l);
        send_frame(l, 0x0A, 0, 0);
        l->step0a = 0;
        for (int i = 0; i < 16; i++) {
            if (l->mask[i]) {
                l->flow = true;
                return;
            }
        }
        l->got03 = l->got04 = l->send05 = l->send06 = false;   /* pending 0x05/0x06 forgotten */
    }
}

/* ─────────────────────────── dispatcher (samyang.md § 2.6) ─────────────────────────── */

/* The configuration of the current switch position (S14). */
static uint8_t sw_cfg(const l135_t *l) { return l->in.m2 ? l->pos_dn : l->pos_up; }

/* The forcing and offset 62, at each pass (S14). */
static void custom_task(l135_t *l)
{
    if (!l->got08) return;
    if (l->mode != 1) {
        l->sw_mf = false;
        return;
    }
    if (!l->body08 || l->old_body) {
        l->pos_up = CFG_AF;
        l->pos_dn = CFG_MF;
    }
    l->sw_mf = sw_cfg(l) == CFG_MF;
}

/* Table 0 of native aperture (S15): 23 codes, six entries each; entry 132 is the 23rd (132 / 6 = 22). The
 * first is the widest aperture that the 0x08 reply publishes, its offsets 0-1 (the template, full:15: BF 11,
 * 4543); the other 22, the exact thirds of protocol.md § 8.1 from f/2 (4608) to f/22.6 (6400, offsets 2-3 of the
 * same 0x08), truncated (samyang.md § 5.5). */
static uint16_t ap_table(int32_t i)
{
    uint8_t r08[202];
    int32_t k = i / 6;
    if (k > 0) return (uint16_t)(AP_F2 + (k - 1) * 256 / 3);
    if (sources135_msg(SRC_R08, r08, sizeof r08) < 3) return 0;
    return (uint16_t)(r08[1] | r08[2] << 8);
}

static int32_t ap_index(uint16_t sp)  /* the first table entry that reaches the setpoint, clamped */
{
    int32_t i = 0;
    if (sp <= ap_table(0)) return 0;
    if (sp >= ap_table(AP_LAST)) return AP_LAST;
    while (ap_table(i) < sp) i++;
    return i;
}

static int32_t ring_step(l135_t *l)   /* the ring step (samyang.md § 5.5: the first after 3 edges) */
{
    int8_t d = 0;
    if (l->ring_ref != 0 || l->ring_cnt % 3 == 0) {
        d = (int8_t)(l->ring_cnt - l->ring_ref);
        l->ring_ref = l->ring_cnt;
    }
    return d;
}

static void h03(l135_t *l, const uint8_t *m)   /* the 0x03: native aperture (S15), iris (S4) */
{
    uint16_t sp = (uint16_t)(m[4] | m[5] << 8);   /* offsets 3-4 */
    uint8_t o12 = m[13];
    bool was = l->ap_on, on = false;
    l->got03 = true;
    l->do_iris = true;
    if (l->mode == 1) {
        on = sw_cfg(l) == CFG_APERTURE && l->body_af;
        l->ap_on = on;
        if (on && !was) l->ap_sync = true;
        if (l->ap_sync && !(o12 & 0x10)) {
            l->ap_hist[l->ap_hist_i] = sp;
            l->ap_hist_i = (uint8_t)((l->ap_hist_i + 1) & 3);
            if (abs((int)l->seq - (int)l->ap_seq) < 3 || l->ap_hist[2] != l->ap_hist[3]) return;
            l->ap_idx = ap_index(sp);
            l->ap_zeroed = false;
            l->ap_sync = false;
        }
        if (o12 & 0x10) {
            l->ap_seq = l->seq;
            l->ap_hist_i = 0;
            l->ap_hist[2] = 0;
            l->ap_hist[3] = 1;
        }
    }
    if (on) {
        if (o12 & 0x08) {
            out_of_model(l, "native aperture, table 1 (bit 3 of offset 12 of the 0x03): not modelled (S15)");
            return;
        }
        if (!l->ap_zeroed) {
            l->ring_cnt = 0;
            l->ring_ref = 0;
            l->ap_zeroed = true;
        }
        l->ap_was = true;
        l->ap_idx += ring_step(l);
        if (l->ap_idx < 0) l->ap_idx = 0;
        if (l->ap_idx > AP_LAST) l->ap_idx = AP_LAST;
        l->ap_pub = ap_table(l->ap_idx);
        l->ap_valid = true;
    } else {
        l->ap_zeroed = false;
        if (!l->ap_was) {
            l->ap_pub = 0;
            l->ap_valid = false;
        }
        l->ap_was = false;
    }
    if (sp != l->iris_setpoint) iris_move(l);  /* S4 */
    l->iris_setpoint = sp;
}

static void handle(l135_t *l, uint8_t type, const uint8_t *m)
{
    switch (type) {
    case 0x01:                        /* the 0x01 flag at FF 01 00 (S14, samyang.md § 5.3) */
        if (m[7] == 0xFF && m[8] == 0x01 && m[9] == 0x00) l->old_body = true;
        send_frame(l, type, 0, 0);
        break;
    case 0x08:                        /* bits 0x02 and 0x04 of the 0x08 (S14, samyang.md § 5.3) */
        if (m[1] & 0x04) l->old_body = false;
        l->body08 = (m[1] & 0x06) != 0;
        l->got08 = true;
        send_frame(l, type, 0, 0);
        break;
    case 0x07: case 0x09:
        send_frame(l, type, 0, 0);    /* immediate replies */
        break;
    case 0x03:
        h03(l, m);
        break;
    case 0x04:                        /* samyang.md § 2.4 */
        l->body_af = (m[4] & 0x02) != 0;   /* offset 3, bit 1 (S15) */
        l->o60 = 0;                   /* S12 */
        l->do_frame = true;
        l->got04 = true;
        break;
    case 0x0A:                        /* deferred to the task; a second 0x0A restarts step 1 (samyang.md § 2.3) */
        memcpy(l->req0a, m, 17);
        l->step0a = 1;
        break;
    case 0x0B:
        l->buf0b = m[1];
        send_frame(l, 0x0B, 0, 0);
        break;
    case 0x0D:                        /* the slot period (samyang.md § 2.4): 60, 50, 48, 60 Hz */
        {
            static const uint16_t HZ[4] = {60, 50, 48, 60};
            l->slot_us = SLOT_US(HZ[m[1] & 3]);
        }
        send_frame(l, 0x0D, 0, 0);
        break;
    case 0x10:                        /* S8 */
        l->msg10 = m[1];
        l->busy_until = l->now + l->p.busy_0x10_us;
        homing_start(l);
        break;
    case 0x1C:                        /* the previous 0x1D is acknowledged (samyang.md § 4.4) */
        if (l->job1d) {
            l->job1d = 0;
            l->ack1d = true;
        }
        l->job1c = 1;
        break;
    case 0x1D:                        /* the previous one is acknowledged (samyang.md § 4.4) */
        if (l->job1d) l->ack1d = true;
        l->job1d = 1;
        memcpy(l->msg1d, m, 5);
        break;
    case 0x3F:
        send_frame(l, 0x3F, 0, 0);
        break;
    case 0x40:
        h40(l, m);
        break;
    default:
        unmodelled(l, type, "type known to the 135, outside the whitelist (spec § 7.1.3)");
        break;
    }
}

static void dispatch(l135_t *l)      /* the dispatcher (samyang.md § 2.6) */
{
    uint16_t i = 0;
    while (i != l->rx_len) {
        uint8_t type = l->rx_payload[i];
        uint16_t n;
        if (type == 0 || type > 0x4C) {
            out_of_model(l, "type outside the reception table: effect not established (samyang.md § 2.6)");
            return;
        }
        n = RX_LEN[type];
        if (n == 0) {                 /* the count does not advance: endless loop (samyang.md § 2.6) */
            l->blocked = true;
            return;
        }
        if ((uint32_t)i + n > l->rx_len) {
            out_of_model(l, "sub-message longer than the end of the frame (samyang.md § 2.6)");
            return;
        }
        if (type == 0x03) l->seq = l->rx_seq;   /* the number of the 0x03 (protocol.md § 3.4) */
        handle(l, type, &l->rx_payload[i]);
        if (l->oom) return;
        i = (uint16_t)(i + n);
    }
    l->rx_state = 0;
}

/* The frame parser (protocol.md § 3, samyang.md § 2.6). An abandoned frame leaves no trace. */
static void parse(l135_t *l)
{
    while (l->rx_state != 9 && l->tail != l->head) {
        uint8_t b = l->ring[l->tail];
        l->tail = (uint16_t)((l->tail + 1) % L135_RX_RING);
        switch (l->rx_state) {
        case 0: if (b == 0xF0) l->rx_state = 1; break;
        case 1: l->rx_len_lo = b; l->rx_state = 2; break;
        case 2:
            if (b != 0) { l->rx_state = 0; break; }         /* more than 255 bytes */
            l->rx_len = l->rx_len_lo;
            if (l->rx_len < 9) { l->rx_state = 0; break; }
            l->rx_len = (uint16_t)(l->rx_len - 8);
            l->rx_state = 3;
            break;
        case 3:
            if (b == 0 || b > 3) l->rx_state = 0;           /* class */
            else { l->rx_cls = b; l->rx_state = 4; }
            break;
        case 4: l->rx_seq = b; l->rx_i = 0; l->rx_state = 5; break;
        case 5:
            l->rx_payload[l->rx_i++] = b;
            if (l->rx_i == l->rx_len) l->rx_state = 6;
            break;
        case 6: l->ck_lo = b; l->rx_state = 7; break;
        case 7: l->ck_hi = b; l->rx_state = 8; break;
        case 8: {
            uint16_t s = (uint16_t)(l->rx_seq + l->rx_cls + l->rx_len_lo);   /* the checksum (protocol.md § 3.1) */
            for (uint16_t i = 0; i < l->rx_len; i++) s = (uint16_t)(s + l->rx_payload[i]);
            if (b == 0x55 && (s & 0xFF) == l->ck_lo && (s >> 8) == l->ck_hi) {
                l->rx_state = 9;
                l->t_dispatch = l->now + l->p.loop_us;   /* S1 */
            } else {
                l->rx_state = 0;
            }
            break;
        }
        default: break;
        }
    }
}

/* ─────────────────────────── handshake (protocol.md § 2) ─────────────────────────── */

static void handshake(l135_t *l)      /* steps 1 to 5 of protocol.md § 2 */
{
    switch (l->hs) {
    case 0: if (l->body_cs) { l->t_hs = l->now; l->hs = 1; } break;
    case 1:
        if (elapsed(l, l->t_hs, l->p.hs_us) && l->body_cs) l->hs = 2;
        break;
    case 2: set_lens_cs(l, true); l->hs = 3; break;
    case 3: l->hs = 4; break;         /* the step 2 output line raised */
    case 4: if (l->p.hs_in_high) { l->t_hs = l->now; l->hs = 5; } break;
    case 5:
        if (elapsed(l, l->t_hs, l->p.hs_us) && l->p.hs_in_high) { l->uart_open = true; l->hs = 6; }
        break;
    case 6: if (!l->body_cs) { l->t_hs = l->now; l->hs = 7; } break;
    case 7: if (elapsed(l, l->t_hs, l->p.hs_us) && !l->body_cs) l->hs = 8; break;
    case 8: set_lens_cs(l, false); l->hs = 0; l->link = 10; break;
    default: break;
    }
}

/* ─────────────────────────── background loop ─────────────────────────── */

static void pass(l135_t *l)
{
    if (!l->powered || l->blocked || l->oom || l->now < l->busy_until) return;
    parse(l);
    if (l->rx_state == 9 && l->now >= l->t_dispatch) {
        dispatch(l);
        if (l->blocked || l->oom || l->now < l->busy_until) return;
    }
    if (l->link == 0) handshake(l);
    if (l->flow && l->tx_state == 0) {                /* only in stream (samyang.md § 2.4) */
        if (l->send05) { l->send05 = false; emit_05(l); }
        if (l->send06) { l->send06 = false; emit_06(l); }
    }
    if (l->do_iris) { l->do_iris = false; homing_iris(l); }
    if (l->do_frame) { l->do_frame = false; frame_processing(l); }
    reply40_task(l);
    task_0a(l);
    custom_task(l);                                   /* at each pass (S14) */
    tx_task(l);
}

static void settle(l135_t *l)
{
    for (int i = 0; i < 12; i++) pass(l);
}

/* ─────────────────────────── interrupts ─────────────────────────── */

static uint64_t t_focus_event(const l135_t *l)   /* arrival or fork edge */
{
    int64_t edge;
    uint32_t v;
    if (!l->moving || l->f.frozen_position) return UINT64_MAX;
    v = speed_steps_per_s(l, l->speed);
    edge = l->target;
    if (l->dir < 0 && !l->pi && l->target <= l->p.fork_low && l->m0 > l->p.fork_low) edge = l->p.fork_low;
    if (l->dir > 0 && l->pi && l->target >= l->p.fork_high && l->m0 < l->p.fork_high) edge = l->p.fork_high;
    {
        uint64_t d = (uint64_t)(edge > l->m0 ? edge - l->m0 : l->m0 - edge);
        return l->t_m0 + (d * 1000000u + v - 1) / v;
    }
}

/* The fork: the edge, the position at the edge, and outside homing in service mode an 'H' (low side)
 * or 'L' (high side) notification, except after 'M' 31 (samyang.md § 6.4). */
static void fork_isr(l135_t *l)
{
    l->pi = !l->pi;
    l->edge = published(l);
    if (l->service && l->homing == 0 && !l->notify_off) {
        uint8_t save[3] = {l->buf40[1], l->buf40[3], l->buf40[4]};
        l->buf40[1] = l->pi ? 'H' : 'L';
        l->buf40[3] = (uint8_t)l->edge;
        l->buf40[4] = (uint8_t)(l->edge >> 8);
        send_frame(l, 0x40, 0, 0);
        l->buf40[1] = save[0];
        l->buf40[3] = save[1];
        l->buf40[4] = save[2];
    }
}

static void focus_event(l135_t *l)
{
    int64_t m = mech(l);
    freeze(l);
    if (m == l->target) {
        l->moving = false;
    }
    if ((l->dir < 0 && !l->pi && m <= l->p.fork_low) || (l->dir > 0 && l->pi && m >= l->p.fork_high)) fork_isr(l);
}

static void slot_isr(l135_t *l)      /* the slots (samyang.md § 2.4) */
{
    switch (l->slot) {
    case 0: if (l->got03) { l->got03 = false; l->send05 = true; } break;
    case 1: if (l->got04) { l->got04 = false; l->send06 = true; } break;
    case 3: if (!l->flow) l->do_iris = true; break;
    case 4: if (!l->flow) l->do_frame = true; break;
    default: break;
    }
    l->slot++;
    if (l->slot == 8) l->slots_on = false;
    else l->t_slot += l->slot_us;
}

static void tx_byte_isr(l135_t *l)
{
    if (l->txq_n == 0) {
        l->tx_isr = false;
        return;
    }
    out_push(l, L135_OUT_BYTE, l->txq[l->txq_head]);
    l->txq_head = (uint16_t)((l->txq_head + 1) % L135_TX_CAP);
    l->txq_n--;
    if (l->txq_n == 0) l->tx_isr = false;
    else l->t_next_byte += l->p.byte_us;
}

static void fire_due(l135_t *l)
{
    if (!l->powered) return;
    if (l->tx_isr && l->t_next_byte <= l->now) tx_byte_isr(l);
    if (l->slots_on && l->t_slot <= l->now) slot_isr(l);
    if (t_focus_event(l) <= l->now) focus_event(l);
    if (l->iris_moving && l->t_iris_end <= l->now) l->iris_moving = false;
}

/* ─────────────────────────── API ─────────────────────────── */

uint64_t l135_next_event(const l135_t *l)
{
    uint64_t t = UINT64_MAX;
#define CAND(x) do { uint64_t c_ = (x); if (c_ > l->now && c_ < t) t = c_; } while (0)
#define CAND_DUE(x) do { uint64_t c_ = (x); if (c_ < t) t = c_ < l->now ? l->now : c_; } while (0)
    if (!l->powered) return t;
    if (l->tx_isr) CAND_DUE(l->t_next_byte);
    if (l->slots_on) CAND_DUE(l->t_slot);
    CAND_DUE(t_focus_event(l));
    if (l->iris_moving) CAND_DUE(l->t_iris_end);
    if (l->blocked || l->oom) return t;
    CAND(l->busy_until);
    if (l->rx_state == 9) CAND(l->t_dispatch);
    if (l->link == 0 && (l->hs == 1 || l->hs == 5 || l->hs == 7)) CAND(l->t_hs + l->p.hs_us + 1);
    if (l->reply40 == 2) CAND(l->t40 + l->p.reply40_us + 1);
    if (l->step0a == 2) CAND(l->t0a + l->p.wait_0a_us + 1);
    if (l->tx_state == 1) CAND(l->tx_hold_until);
    if (l->tx_state == 4) CAND(l->t_tx + l->p.lens_cs_tail_us + 1);
#undef CAND
#undef CAND_DUE
    return t;
}

void l135_advance(l135_t *l, uint64_t t)
{
    for (;;) {
        uint64_t te = l135_next_event(l);
        if (te > t || te == UINT64_MAX) break;
        l->now = te;
        fire_due(l);
        settle(l);
    }
    if (t > l->now) l->now = t;
}

/* All the state between `powered` and the outputs is 0 at startup: every session variable of the
 * lens is zero there (samyang.md § 2.1). Parameters, faults, clock and outputs already
 * produced are not the lens: they stay. */
static void reset_ram(l135_t *l)
{
    memset((char *)l + offsetof(l135_t, powered), 0, offsetof(l135_t, out) - offsetof(l135_t, powered));
    l->slot_us = SLOT_US(60u);                      /* 60 Hz before any 0x0D (samyang.md § 2.4) */
    l->m0 = l->p.initial_position;
    l->t_m0 = l->now;
    l->pi = l->p.initial_position <= l->p.fork_low;
    l->pos_up = l->custom >> 4;                     /* the flash reloaded (S14) */
    l->pos_dn = l->custom & 0x0F;
    l->body_af = true;                              /* taken as set before any 0x04 (S15) */
}

void l135_init(l135_t *l, const l135_params_t *p)
{
    memset(l, 0, sizeof *l);
    l->p = *p;
    l->custom = 0x10;                  /* factory (S13) */
    reset_ram(l);
}

void l135_power(l135_t *l, uint64_t t, bool on)
{
    l135_advance(l, t);
    if (on && !l->powered) {
        reset_ram(l);
        l->powered = true;
        l->busy_until = t + l->p.boot_us;   /* link 0: handshake, UART closed */
    } else if (!on && l->powered) {
        set_lens_cs(l, false);
        l->powered = false;
    }
    settle(l);
}

void l135_start_powered(l135_t *l, uint64_t t, bool flow, bool service)
{
    l135_advance(l, t);
    reset_ram(l);
    l->powered = true;
    l->link = 10;
    l->uart_open = true;
    l->mode = 1;                       /* a homing with iris has taken place, button not held */
    l->service = l->notify = service;
    memcpy(l->mask, TRACED_MASK, 16);
    layout(l);
    l->flow = flow;
}

void l135_body_cs(l135_t *l, uint64_t t, bool high)
{
    l135_advance(l, t);
    l->body_cs = high;
    settle(l);
}

void l135_byte(l135_t *l, uint64_t t, uint8_t b)
{
    l135_advance(l, t);
    if (l->powered && l->uart_open && l->body_cs) {    /* stored only with BODY_CS high (samyang.md § 2.6) */
        uint16_t next = (uint16_t)((l->head + 1) % L135_RX_RING);
        if (next == l->tail) out_of_model(l, "receive ring buffer full");
        else {
            l->ring[l->head] = b;
            l->head = next;
        }
    }
    settle(l);
}

void l135_vd(l135_t *l, uint64_t t)  /* one VD edge (samyang.md § 2.4) */
{
    l135_advance(l, t);
    if (!l->powered) return;
    if (l->flow) l->seq = l->seq == 0xEF ? 0 : (uint8_t)(l->seq + 1);   /* protocol.md § 3.4 */
    if (l->iris_armed) {
        l->iris_armed = false;
        l->iris_moving = true;
        l->t_iris_end = l->now + l->p.iris_move_us;
    }
    vd_focus(l);
    l->slot = 0;
    l->slots_on = true;
    l->t_slot = l->now + l->slot_us;
    settle(l);
}

void l135_ring_edge(l135_t *l, uint64_t t, bool up)   /* one ring edge (S12) */
{
    l135_advance(l, t);
    if (!l->powered) return;
    l->ring_cnt += up ? 1 : -1;
    if (sw_cfg(l) == CFG_AF) l->o60 = up ? 0x01 : 0xFF;
    settle(l);
}

bool l135_out(l135_t *l, l135_out_t *o)
{
    if (l->out_n == 0) return false;
    *o = l->out[l->out_head];
    l->out_head = (l->out_head + 1) % L135_OUT_CAP;
    l->out_n--;
    return true;
}

bool l135_blocked(const l135_t *l) { return l->blocked; }
bool l135_out_of_model(const l135_t *l) { return l->oom; }
uint32_t l135_unmodelled(const l135_t *l, uint8_t type) { return l->unmodelled[type]; }
int32_t l135_position(const l135_t *l) { return published(l); }
