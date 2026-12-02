/* SESSION and TRANSACTION against the unchanged fake 135: startup, lines at rest, MOTION and the command box, the
 * XDETECT interlock, the journal, RESTORING, resends, loss and recovery, the ring according to the lens's Custom
 * switch. Run by 4_Firmware/run.sh; its argument is the directory of the lens traces (4_Firmware/traces).
 *
 * The session runs as is on top of the simulated PHY (sim/phy_sim.c) and the fake 135 (sim/lens135.c), both
 * unchanged. To see what it does on the wire without touching the simulated PHY, the program is linked with --wrap
 * (sim/test/programs.sh): bsk_phy_send, bsk_phy_body_cs, bsk_phy_rail, bsk_phy_vd, bsk_phy_lines and bsk_phy_poll go
 * through the __wrap_ functions below, which record and then call the real one; after each command, the lines rule
 * is checked on the state the simulated PHY records (phy_sim_wires).
 *
 * What is compared with the trace astro-normal.txt (its lines are cited in TRACE_TX; the trace is frozen captured
 * data): the message of the init requests, type and body; neither the sequence number nor the checksum. Declared
 * deviations, by design: the 0x3F, absent from the trace; no 0x40 frame where the trace shows 'V' (line 258),
 * 'F' 0x32 and 'M'; byte 1 of the 0x08, 06 instead of the trace's 02 (the 0x04 bit of a modern body set; line 228). */
#define _POSIX_C_SOURCE 200809L   /* setitimer, the duration guard */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bsk_bench_core.h"
#include "bsk_journal.h"
#include "bsk_session.h"
#include "frame.h"
#include "jdecode.h"
#include "lens_sim_135.h"
#include "phy_sim.h"
#include "store_sim.h"

#define MS 1000u
#define DROP (2 * MS)   /* the 2 ms of the drop, written by hand (a mutant of D2_DROP_US turns red) */
#define T0 (1000u * MS)

static int checks, fails;

/* A machine that never returns control is a failure, not a crash: the duration guard reports it like a check
 * (exit 1), and mutants.sh counts it as killed. */
/* The sanitizers slow this program down (16 s under ASan): 4_Firmware/run.sh raises its guard for that pass. */
#include "duration_guard.h"

#define CHECK(c, ...)                                                   \
    do {                                                                \
        checks++;                                                       \
        if (!(c)) {                                                     \
            fails++;                                                    \
            printf("  FAILURE %s:%d: ", __FILE__, __LINE__);             \
            printf(__VA_ARGS__);                                        \
            printf("\n");                                               \
        }                                                               \
    } while (0)

/* ─────────────────────────── what the board does on the wire ─────────────────────────── */

typedef enum { A_SEND, A_BODY_CS, A_RAIL, A_VD, A_RX, A_LINES } act_kind_t;
typedef struct {
    act_kind_t  kind;
    uint64_t    t;
    bsk_frame_t frame;   /* A_SEND: sent; A_RX: received */
    bool        on;      /* A_BODY_CS, A_RAIL, A_LINES (true: driven) */
    bsk_rail_t  rail;
    uint16_t    hz;
    bool        refused; /* A_RAIL, A_VD, A_LINES: refused by the XDETECT interlock */
} act_t;

#define LOG_CAP 200000u
static act_t LOG[LOG_CAP];
static size_t n_log;

static void note(act_t a)
{
    if (a.kind != A_RX) a.t = phy_sim_now();   /* received: the instant of the PHY event */
    if (n_log < LOG_CAP) LOG[n_log] = a;
    n_log++;
}

/* The lines rule: a line driven towards the lens (TXD, BODY_CS, VD) is driven, at any level, only once both rails
 * are established — logic rail on for 100 ms, motor rail for 50 ms (S_RAIL_LOGIC, S_RAIL_MOTOR); otherwise it is at
 * rest (high impedance, pulled low): at startup, in OFF, every time the rails are cut. And a frame is sent only with
 * TXD routed. Checked after each command of the session to the PHY, in every test; a violation is a failure. */
#define LOGIC_UP_US (100u * MS)
#define MOTOR_UP_US (50u * MS)

static unsigned wire_faults;

static bool rest_all(void)
{
    const phy_sim_wires_t *w = phy_sim_wires();
    return w->txd == PHY_SIM_REST && w->body_cs == PHY_SIM_REST && w->vd == PHY_SIM_REST;
}

static bool rails_up(void)
{
    const phy_sim_wires_t *w = phy_sim_wires();
    uint64_t now = phy_sim_now();
    return w->rail[BSK_RAIL_LOGIC] && w->rail[BSK_RAIL_MOTOR] && now >= w->rail_t[BSK_RAIL_LOGIC] + LOGIC_UP_US &&
           now >= w->rail_t[BSK_RAIL_MOTOR] + MOTOR_UP_US;
}

static void wires_check(const char *after)
{
    if (rest_all() || rails_up()) return;
    wire_faults++;
    CHECK(0, "line driven without the rails up, at %llu µs, after %s", (unsigned long long)phy_sim_now(), after);
}

bsk_err_t __real_bsk_phy_send(const bsk_frame_t *f);
bsk_err_t __wrap_bsk_phy_send(const bsk_frame_t *f);
void __real_bsk_phy_body_cs(bool high);
void __wrap_bsk_phy_body_cs(bool high);
bool __real_bsk_phy_rail(bsk_rail_t rail, bool on);
bool __wrap_bsk_phy_rail(bsk_rail_t rail, bool on);
bool __real_bsk_phy_vd(uint16_t hz);
bool __wrap_bsk_phy_vd(uint16_t hz);
bool __real_bsk_phy_lines(bool drive);
bool __wrap_bsk_phy_lines(bool drive);
bool __real_bsk_phy_poll(bsk_phy_event_t *ev);
bool __wrap_bsk_phy_poll(bsk_phy_event_t *ev);

bsk_err_t __wrap_bsk_phy_send(const bsk_frame_t *f)
{
    note((act_t){.kind = A_SEND, .frame = *f});
    if (phy_sim_wires()->txd == PHY_SIM_REST) {
        wire_faults++;
        CHECK(0, "frame 0x%02X sent with TXD not routed, at %llu µs", f->msg[0], (unsigned long long)phy_sim_now());
    }
    return __real_bsk_phy_send(f);
}
void __wrap_bsk_phy_body_cs(bool high)
{
    note((act_t){.kind = A_BODY_CS, .on = high});
    __real_bsk_phy_body_cs(high);
    wires_check("BODY_CS");
}
/* Each command is recorded with what the PHY did with it (refused: the XDETECT interlock refused it). */
bool __wrap_bsk_phy_rail(bsk_rail_t rail, bool on)
{
    bool ok = __real_bsk_phy_rail(rail, on);
    note((act_t){.kind = A_RAIL, .rail = rail, .on = on, .refused = !ok});
    wires_check(on ? "a rail switched on" : "a rail cut");
    return ok;
}
bool __wrap_bsk_phy_vd(uint16_t hz)
{
    bool ok = __real_bsk_phy_vd(hz);
    note((act_t){.kind = A_VD, .hz = hz, .refused = !ok});
    wires_check("the VD");
    return ok;
}
bool __wrap_bsk_phy_lines(bool drive)
{
    bool ok = __real_bsk_phy_lines(drive);
    note((act_t){.kind = A_LINES, .on = drive, .refused = !ok});
    wires_check(drive ? "the lines driven" : "the lines released");
    return ok;
}

/* The VD edges reported by the PHY. */
static uint64_t VD_EDGES[65536];
static size_t n_vd;
static size_t n_rx_ev;      /* the reception events (frames, errors) reported to SESSION */

bool __wrap_bsk_phy_poll(bsk_phy_event_t *ev)
{
    bool got = __real_bsk_phy_poll(ev);
    if (got && (ev->kind == BSK_PHY_FRAME || ev->kind == BSK_PHY_ERROR)) n_rx_ev++;
    if (got && ev->kind == BSK_PHY_FRAME) note((act_t){.kind = A_RX, .t = ev->t_us, .frame = ev->u.frame});
    if (got && ev->kind == BSK_PHY_VD && n_vd < sizeof VD_EDGES / sizeof VD_EDGES[0]) VD_EDGES[n_vd++] = ev->t_us;
    return got;
}

/* ─────────────────────────── a lost or corrupted frame ─────────────────────────── */

/* The rules of the simulated PHY's hook (phy_sim_fault): the next `n` frames in direction `to_lens` that carry a
 * message of type `type` get fate `fate`; `hit` counts them, `t_hit` records the instant of the last one. A frame
 * carries a type through its first message, through the one following the 0x04 (the attached 0x1D) or through an
 * ack following the 0x06 (offset 40 onwards). Forgotten at each bench. */
typedef struct { bool to_lens; uint8_t type; unsigned n; phy_sim_fate_t fate; unsigned hit; uint64_t t_hit; } rule_t;
static rule_t RULES[8];
static size_t n_rules;

static bool carries(const bsk_frame_t *f, uint8_t type)
{
    if (f->msg[0] == type) return true;
    if (f->msg[0] == 0x04 && f->len > 14) return f->msg[14] == type;
    if (f->msg[0] == 0x06)
        for (size_t k = 40; k + 1 < f->len; k += 2)
            if (f->msg[k] == type) return true;
    return false;
}

static phy_sim_fate_t fault(bool to_lens, const bsk_frame_t *f)
{
    for (size_t i = 0; i < n_rules; i++) {
        rule_t *r = &RULES[i];
        if (r->to_lens == to_lens && r->n && carries(f, r->type)) {
            r->n--;
            r->hit++;
            r->t_hit = phy_sim_now();
            return r->fate;
        }
    }
    return PHY_SIM_PASS;
}

/* One more rule; returns it. */
static rule_t *lose(bool to_lens, uint8_t type, unsigned n, phy_sim_fate_t fate)
{
    RULES[n_rules] = (rule_t){.to_lens = to_lens, .type = type, .n = n, .fate = fate};
    phy_sim_fault(fault);
    return &RULES[n_rules++];
}

/* ─────────────────────────── the bench ─────────────────────────── */

static l135_t L;
static l135_params_t LP;
static bsk_session_params_t P;
static uint32_t refused0;

typedef struct { uint64_t t; uint8_t state; } chg_t;
static chg_t chg[512];
static size_t n_chg;
static uint8_t last_state;
static chg_t mchg[512];     /* the motion_state changes */
static size_t n_mchg;
static uint8_t last_mv;

/* The acks, timestamped when read (after each step, and after each submission). */
typedef struct { bsk_ack_t a; uint64_t t; } ack_rec_t;
static ack_rec_t ACKS[256];
static size_t n_acks;
static uint32_t seq_n;

static bsk_status_t status(void)
{
    bsk_status_t s;
    bsk_session_status(&s);
    return s;
}

/* phy_sim_next does not count the D2 debounce: the bench knows it, it set it up (d2()). */
static uint64_t d2_due;

static void d2(bool present)
{
    phy_sim_d2(present);
    d2_due = phy_sim_now() + D2_DEBOUNCE_US;
}

/* After a step or a submission: the acks read, the state changes recorded. */
static void observe(void)
{
    bsk_ack_t a;
    bsk_status_t st = status();
    uint64_t t = phy_sim_now();
    while (bsk_session_ack(&a))
        if (n_acks < sizeof ACKS / sizeof ACKS[0]) ACKS[n_acks++] = (ack_rec_t){a, t};
    if (st.session_state != last_state && n_chg < sizeof chg / sizeof chg[0]) chg[n_chg++] = (chg_t){t, st.session_state};
    last_state = st.session_state;
    if (st.motion_state != last_mv && n_mchg < sizeof mchg / sizeof mchg[0]) mchg[n_mchg++] = (chg_t){t, st.motion_state};
    last_mv = st.motion_state;
}

static void run_to(uint64_t t_end)
{
    uint64_t prev = UINT64_MAX;
    unsigned same = 0;
    for (;;) {
        uint64_t t = phy_sim_next(), ts = bsk_session_next();
        if (ts < t) t = ts;
        if (d2_due > phy_sim_now() && d2_due < t) t = d2_due;
        if (t > t_end) t = t_end;
        phy_sim_run(t);
        bsk_session_step(t);
        observe();
        if (t >= t_end) break;
        same = t == prev ? same + 1 : 0;
        prev = t;
        if (same > 100000) {   /* time stands still: a deadline never handled */
            CHECK(0, "time no longer advances at %llu µs", (unsigned long long)t);
            break;
        }
    }
}

static void run_for(uint64_t us) { run_to(phy_sim_now() + us); }

static uint64_t entered(uint8_t state, uint64_t after)
{
    for (size_t i = 0; i < n_chg; i++)
        if (chg[i].state == state && chg[i].t >= after) return chg[i].t;
    return 0;
}

/* The same for MOTION. */
static uint64_t mv_entered(uint8_t state, uint64_t after)
{
    for (size_t i = 0; i < n_mchg; i++)
        if (mchg[i].state == state && mchg[i].t >= after) return mchg[i].t;
    return 0;
}

/* The 135 powered off, D2 absent, clock at 0; the session in OFF. */
static void bench(void)
{
    l135_params_default(&LP);
    l135_init(&L, &LP);
    phy_sim_init(lens_sim_135(&L), 0);
    bsk_session_params_default(&P);
    store_sim_reset();                              /* no mark stored */
    bsk_session_init(&P);
    n_rules = 0;                                    /* no frame lost */
    n_log = 0;
    n_chg = 0;
    n_mchg = 0;
    n_acks = 0;
    n_vd = 0;
    d2_due = 0;
    last_state = SESSION_OFF;
    last_mv = MOTION_IDLE;
    refused0 = bsk_bench_refused();
    run_to(T0);
}

/* The lens powered and its mount closed, at the current instant. */
static void mount(void)
{
    l135_power(&L, phy_sim_now(), true);
    d2(true);
}

/* Submits a command at the current instant; returns its seq. */
static uint32_t cmd(bsk_cmd_op_t op, int32_t arg)
{
    bsk_cmd_t c = {.seq = ++seq_n, .op = op, .arg = arg};
    bsk_session_command(&c);
    observe();
    return c.seq;
}

/* The k-th ack of `seq` (0: the first), NULL if it does not exist. */
static const ack_rec_t *ack_of(uint32_t seq, unsigned k)
{
    for (size_t i = 0; i < n_acks; i++)
        if (ACKS[i].a.seq == seq && k-- == 0) return &ACKS[i];
    return NULL;
}

static unsigned acks_of(uint32_t seq)
{
    unsigned n = 0;
    for (size_t i = 0; i < n_acks; i++) n += ACKS[i].a.seq == seq;
    return n;
}

/* `seq` received exactly ACK_REJECTED with `why`. */
static bool rejected(uint32_t seq, bsk_err_t why)
{
    const ack_rec_t *a = ack_of(seq, 0);
    return acks_of(seq) == 1 && a->a.result == ACK_REJECTED && a->a.reason == why;
}

/* `seq` received ACK_ACCEPTED then `r` with `why`, nothing else; `t`: the instant of the final one (NULL: not
 * applicable). */
static bool accepted_then(uint32_t seq, bsk_ack_result_t r, bsk_err_t why, uint64_t *t)
{
    const ack_rec_t *a = ack_of(seq, 0), *b = ack_of(seq, 1);
    if (acks_of(seq) != 2 || a->a.result != ACK_ACCEPTED || b->a.result != r || b->a.reason != why) return false;
    if (t) *t = b->t;
    return true;
}

/* The MOTION states published from change `from` on, exactly `n`, in order. */
static bool motion_seq(size_t from, const uint8_t *st, size_t n)
{
    if (n_mchg - from != n) return false;
    for (size_t i = 0; i < n; i++)
        if (mchg[from + i].state != st[i]) return false;
    return true;
}

static long find(size_t from, act_kind_t kind, uint8_t cls, uint8_t type)
{
    for (size_t i = from; i < n_log && i < LOG_CAP; i++)
        if (LOG[i].kind == kind && (kind != A_SEND || LOG[i].frame.cls == cls) &&
            ((kind != A_SEND && kind != A_RX) || LOG[i].frame.msg[0] == type))
            return (long)i;
    return -1;
}

static size_t count_sent(uint64_t from, uint64_t to, uint8_t type)
{
    size_t n = 0;
    for (size_t i = 0; i < n_log && i < LOG_CAP; i++)
        if (LOG[i].kind == A_SEND && LOG[i].t >= from && LOG[i].t < to && LOG[i].frame.msg[0] == type) n++;
    return n;
}

static size_t count_sent_from(size_t from, uint8_t type)
{
    size_t n = 0;
    for (size_t i = from; i < n_log && i < LOG_CAP; i++) n += LOG[i].kind == A_SEND && LOG[i].frame.msg[0] == type;
    return n;
}

/* The 0x04 + 0x1D frames sent since entry `from` of the journal; the last one in `m1d`. */
static size_t count_1d(size_t from, uint8_t *m1d)
{
    size_t n = 0;
    for (size_t i = from; i < n_log && i < LOG_CAP; i++)
        if (LOG[i].kind == A_SEND && LOG[i].frame.msg[0] == 0x04 && LOG[i].frame.len == 19 && LOG[i].frame.msg[14] == 0x1D) {
            if (m1d) memcpy(m1d, LOG[i].frame.msg + 14, 5);
            n++;
        }
    return n;
}

static size_t count_af(size_t from)
{
    size_t n = 0;
    for (size_t i = from; i < n_log && i < LOG_CAP; i++)
        n += LOG[i].kind == A_SEND && LOG[i].frame.msg[0] == 0x03 && (LOG[i].frame.msg[13] & 0x10);
    return n;
}

/* Nothing done on the wire since entry `from` of the journal: no frame, no BODY_CS, no rail, no VD. */
static bool quiet_from(size_t from)
{
    for (size_t i = from; i < n_log && i < LOG_CAP; i++)
        if (LOG[i].kind != A_RX) return false;
    return true;
}

/* The 0x03 sent since entry `from` all carry the aperture setpoint `code` at offsets 3-6, little-endian, twice; at
 * least one 0x03. */
static bool ap03_all(size_t from, uint16_t code)
{
    size_t n = 0;
    for (size_t i = from; i < n_log && i < LOG_CAP; i++) {
        const bsk_frame_t *f = &LOG[i].frame;
        if (LOG[i].kind != A_SEND || f->msg[0] != 0x03) continue;
        if (f->msg[4] != (uint8_t)code || f->msg[5] != code >> 8 || f->msg[6] != (uint8_t)code || f->msg[7] != code >> 8)
            return false;
        n++;
    }
    return n > 0;
}

static bool any_40(void)
{
    for (size_t i = 0; i < n_log && i < LOG_CAP; i++)
        if (LOG[i].kind == A_SEND && LOG[i].frame.msg[0] == 0x40) return true;
    return false;
}

static bool lens_clean(void)
{
    for (int t = 0; t < 256; t++)
        if (l135_unmodelled(&L, (uint8_t)t)) return false;
    return !l135_out_of_model(&L) && !l135_blocked(&L);
}

/* ─────────────────────────── the traces ─────────────────────────── */

/* astro-normal.txt: the init requests of the trace, in order */
static const struct { int line; uint8_t type; } TRACE_TX[] = {
    {222, 0x01}, {225, 0x07}, {228, 0x08}, {234, 0x0B}, {236, 0x09}, {238, 0x0D}, {241, 0x10}, {254, 0x0A},
};
#define N_TRACE_TX (sizeof TRACE_TX / sizeof TRACE_TX[0])

/* The message of the frame sent on line `line` ("… * tx <ms> F0 … 55"). */
static bool trace_msg(const char *dir, int line, bsk_frame_t *f)
{
    char path[512], buf[2048];
    uint8_t b[BSK_FRAME_MAX];
    FILE *fp;
    int n = 0;
    const char *p;
    size_t k;
    snprintf(path, sizeof path, "%s/sy135-2026-09-20-astro-normal.txt", dir);
    fp = fopen(path, "r");
    if (!fp) return false;
    while (fgets(buf, sizeof buf, fp) && ++n < line) {}
    fclose(fp);
    if (n != line) return false;
    buf[strcspn(buf, "\r\n")] = 0;
    p = strstr(buf, "* tx ");
    if (!p) return false;
    p = strchr(p + 5, ' ');
    if (!p) return false;
    k = fr_hex(p + 1, b, sizeof b);
    return k && fr_decode(b, k, f) == E_OK;
}

/* ─────────────────────────── the tests ─────────────────────────── */

/* The limits published by the fake 135: offsets 7-10 of its 0x06, `31 36 12 78` (template of dump05:11,
 * sim/sources135.c), 13873 and 30738: 150 steps inside the 135's low software limit and 250 inside the high one
 * (13723, 30988: 7_Docs/E-Mount/samyang.md § 4.3). */
#define MODEL_MIN 13873
#define MODEL_MAX 30738
/* The applied limits, 5 steps inside the published ones: the end stop is never reached (PROTOCOL.md, `r`). */
#define LIM_MIN (MODEL_MIN + 5)
#define LIM_MAX (MODEL_MAX - 5)

/* A cold start of the fake 135: READY, its init requests those of the trace, in its order, type and body, with only
 * the declared deviations of the head of file; no 0x40 frame, nothing refused by bench_core, no homing of the board's
 * own (a lens that ends its init at rest is not homed again); the limits the 0x06's, 5 steps inward; each 0x03 at
 * f/1.8, brought to the range. The init is the sequence a real lens was traced answering, and no other. */
static void t_cold_start(const char *traces)
{
    size_t k = 0;
    long i, i06, i0a, i1c;
    bsk_status_t s;
    printf("cold start of the fake 135: READY, init requests compared with the traces, no 0x40 frame\n");
    bench();
    mount();
    run_for(4000 * MS);
    s = status();
    CHECK(s.session_state == SESSION_READY && s.last_error == E_OK, "READY (state %u)", s.session_state);
    for (size_t j = 0; j < n_log && j < LOG_CAP; j++) {
        bsk_frame_t tr;
        const bsk_frame_t *f = &LOG[j].frame;
        if (LOG[j].kind != A_SEND || f->cls != 2) continue;
        if (f->msg[0] == 0x3F) {
            CHECK(k == 2, "the 0x3F between the 0x07 and the 0x08 (declared deviation: absent from the traces)");
            continue;
        }
        CHECK(k < N_TRACE_TX && f->msg[0] == TRACE_TX[k].type, "request %zu: 0x%02X", k, f->msg[0]);
        if (k < N_TRACE_TX) {
            CHECK(trace_msg(traces, TRACE_TX[k].line, &tr), "astro-normal:%d readable", TRACE_TX[k].line);
            if (f->msg[0] == 0x08)   /* declared deviation, 0x08 byte 1: the trace's 02 -> 06 (head of file) */
                CHECK(tr.len == f->len && f->len > 2 && tr.msg[0] == 0x08 && tr.msg[1] == 0x02 && f->msg[1] == 0x06 &&
                          !memcmp(tr.msg + 2, f->msg + 2, f->len - 2u),
                      "0x08: flags 06 (astro-normal:%d, the v1: 02), the rest identical (%02X)", TRACE_TX[k].line,
                      f->len > 1 ? f->msg[1] : 0xFFu);
            else
                CHECK(tr.len == f->len && !memcmp(tr.msg, f->msg, f->len), "0x%02X identical to astro-normal:%d, type and body",
                      f->msg[0], TRACE_TX[k].line);
        }
        k++;
    }
    CHECK(k == N_TRACE_TX, "the eight requests of the trace, in its order, and nothing else (%zu)", k);
    CHECK(!any_40(), "no 0x40 frame");
    CHECK(lens_clean(), "no 'not modeled': the fake 135 served everything");
    i06 = -1;
    for (i = find(0, A_RX, 0, 0x06); i >= 0; i = find((size_t)i + 1, A_RX, 0, 0x06)) i06 = i;
    CHECK(i06 >= 0 && s.position_valid &&
              s.focus_position == (int32_t)(LOG[i06].frame.msg[3] | LOG[i06].frame.msg[4] << 8),
          "published position: that of the last 0x06 received, offsets 2-3 (%ld)", (long)s.focus_position);
    CHECK(s.lens_id_product == 8 && !strcmp(s.lens_name, "SAMYANG AF 135mm F1.8"), "0x3F identity and name published");
    i0a = find(0, A_SEND, 2, 0x0A);
    i1c = find(0, A_SEND, 1, 0x1C);
    CHECK(i0a >= 0 && i1c < 0 && entered(SESSION_HOMING, 0) == 0,
          "init done: READY without the driver's homing (no 0x1C, no HOMING; lensctl.c:232)");
    CHECK(s.focus_min == LIM_MIN && s.focus_max == LIM_MAX, "limits: those of the fake's 0x06, 5 steps inward, %d / %d",
          (int)s.focus_min, (int)s.focus_max);
    CHECK(ap03_all(0, 0x11BF), "each 0x03 carries BF 11 BF 11 at offsets 3-6: f/1.8 of each session (std.c:123, B2 11), "
          "brought down to the minimum of the 0x08 range, BF 11");
    CHECK(bsk_bench_refused() == refused0, "no frame refused by bench_core");
}

/* A lens left powered: the handshake gets no reply and the 0x01 leaves at its 500 ms deadline; the lens answers it and
 * the start-up reaches READY with the 0x06's limits, without a second homing. */
static void t_powered(void)
{
    long ihs, i01;
    printf("lens left powered: handshake without reply, 0x01 and the rest, limits at init, READY\n");
    bench();
    l135_start_powered(&L, phy_sim_now(), true, false);
    d2(true);
    run_for(4000 * MS);
    ihs = find(0, A_BODY_CS, 0, 0);
    while (ihs >= 0 && !LOG[ihs].on) ihs = find((size_t)ihs + 1, A_BODY_CS, 0, 0);
    i01 = find(0, A_SEND, 2, 0x01);
    CHECK(ihs >= 0 && i01 >= 0 && LOG[i01].t == LOG[ihs].t + 500 * MS, "0x01 at the handshake deadline");
    CHECK(find(0, A_RX, 0, 0x01) >= 0, "the 0x01 gets a reply");
    CHECK(status().session_state == SESSION_READY, "READY");
    CHECK(status().focus_min == LIM_MIN && status().focus_max == LIM_MAX,
          "limits of the 0x06, the same as cold: %d / %d", (int)status().focus_min, (int)status().focus_max);
    CHECK(find(0, A_SEND, 1, 0x1C) < 0 && find(0, A_SEND, 2, 0x10) >= 0 &&
              find((size_t)find(0, A_SEND, 2, 0x10) + 1, A_SEND, 2, 0x10) < 0 && entered(SESSION_HOMING, 0) == 0,
          "warm: no second homing (no 0x1C, no 0x10 08, no HOMING)");
    CHECK(!any_40() && lens_clean() && bsk_bench_refused() == refused0, "no 0x40 frame, nothing refused, nothing outside the model");
}

/* A silent lens, D2 present: each failed start-up goes to RECOVERING without a rail cut, then POWERING 3 s later and
 * a new handshake; the fourth failure is FAULT, E_LOST, after four attempts of six 0x01 and a soft-reset 0x0A each.
 * The attempts are bounded: a dead lens ends in a stated fault, not in an endless loop. */
static void t_silent(void)
{
    uint64_t t = 0, tr;
    int n = 0;
    printf("mute lens (silent), D2 present: failures counted (E5), FAULT and E_LOST at the 4th\n");
    bench();
    L.f.silent = true;
    mount();
    run_for(30000 * MS);
    for (tr = entered(SESSION_RECOVERING, t); tr; tr = entered(SESSION_RECOVERING, t)) {
        uint64_t tp = entered(SESSION_POWERING, tr);
        long ib;
        n++;
        CHECK(tp == tr + 3000 * MS, "failure %d: RECOVERING published 3 s (without cut)", n);
        ib = find(0, A_BODY_CS, 0, 0);
        while (ib >= 0 && !(LOG[ib].t > tp && LOG[ib].on)) ib = find((size_t)ib + 1, A_BODY_CS, 0, 0);
        CHECK(ib >= 0 && LOG[ib].t == tp + 115 * MS, "failure %d: then POWERING, and the handshake sent again", n);
        t = tp;
    }
    CHECK(n == 3, "three resumes (%d)", n);
    CHECK(status().session_state == SESSION_FAULT && status().last_error == E_LOST, "at the 4th failure: FAULT, E_LOST");
    CHECK(count_sent(0, phy_sim_now(), 0x01) == 24 && count_sent(0, phy_sim_now(), 0x0A) == 4,
          "four attempts: six 0x01 and the soft-reset 0x0A each");
    CHECK(bsk_bench_refused() == refused0, "no frame refused by bench_core");
}

/* Silence in READY: the loss is declared 2 s after the last telemetry (0x05 or 0x06), RECOVERING, then POWERING 3 s
 * later without a rail cut, and a new 0x01. The loss detector runs on telemetry alone, the lens's only proof of
 * life. */
static void t_loss(void)
{
    uint64_t ts, tr, tlast = 0;
    long i;
    printf("silence in READY: loss at 2 s (E6), RECOVERING, new attempt\n");
    bench();
    mount();
    run_for(4000 * MS);
    CHECK(status().session_state == SESSION_READY, "READY");
    ts = phy_sim_now();
    L.f.silent = true;
    run_for(8000 * MS);
    for (i = find(0, A_RX, 0, 0x05); i >= 0; i = find((size_t)i + 1, A_RX, 0, 0x05)) if (LOG[i].t > tlast) tlast = LOG[i].t;
    for (i = find(0, A_RX, 0, 0x06); i >= 0; i = find((size_t)i + 1, A_RX, 0, 0x06)) if (LOG[i].t > tlast) tlast = LOG[i].t;
    tr = entered(SESSION_RECOVERING, ts);
    CHECK(tr == tlast + 2000 * MS + 1,
          "RECOVERING 2 s after the last telemetry (%lld µs)", (long long)(tr - tlast));
    CHECK(entered(SESSION_POWERING, tr) == tr + 3000 * MS, "then POWERING, 3 s later (without cut)");
    CHECK(count_sent(tr + 3000 * MS, phy_sim_now(), 0x01) >= 1, "new attempt: 0x01");
    CHECK(bsk_bench_refused() == refused0, "no frame refused by bench_core");
}

/* D2 drops during the init's 0x10: OFF at the cut, 2 ms after the drop; nothing more sent, rails cut, VD stopped,
 * position and identity forgotten; D2 back, READY. A removed lens is never spoken to, and what was read of it is
 * not carried over to the next one. */
static void t_d2_during_10(void)
{
    long i10;
    uint64_t t10, toff;
    printf("D2 drops during the init 0x10: OFF 2 ms later\n");
    bench();
    mount();
    for (i10 = -1; i10 < 0 && phy_sim_now() < T0 + 3000 * MS; i10 = find(0, A_SEND, 2, 0x10)) run_for(1 * MS);
    CHECK(i10 >= 0, "0x10 sent");
    t10 = phy_sim_now();
    d2(false);
    run_for(3000 * MS);
    toff = entered(SESSION_OFF, t10);
    CHECK(toff == t10 + DROP, "OFF at the cut, 2 ms after the D2 drop");
    CHECK(count_sent(toff, phy_sim_now(), 0x0A) == 0 && count_sent(toff, phy_sim_now(), 0x03) == 0,
          "no frame any more: no 0x0A, no loop");
    CHECK(status().session_state == SESSION_OFF && !status().position_valid && status().lens_id_product == 0,
          "OFF, session forgotten");
    {
        bool rail_m = false, rail_l = false, vd0 = false;
        for (size_t j = 0; j < n_log && j < LOG_CAP; j++) {
            if (LOG[j].t != toff) continue;
            if (LOG[j].kind == A_RAIL && !LOG[j].on && LOG[j].rail == BSK_RAIL_MOTOR) rail_m = true;
            if (LOG[j].kind == A_RAIL && !LOG[j].on && LOG[j].rail == BSK_RAIL_LOGIC) rail_l = true;
            if (LOG[j].kind == A_VD && LOG[j].hz == 0) vd0 = true;
        }
        CHECK(rail_m && rail_l && vd0, "rails cut, VD stopped");
    }
    CHECK(bsk_bench_refused() == refused0, "no frame refused by bench_core");
}

/* A fake 135 cold-started, READY. */
static void ready(void)
{
    bench();
    mount();
    run_for(4000 * MS);
    CHECK(status().session_state == SESSION_READY, "READY");
}

/* ─────────────────────────── the lines at rest ─────────────────────────── */

/* The first `kind` from entry `from` of the journal at instant t at the earliest, with `on` if it matters; -1
 * otherwise. */
static long act_from(size_t from, act_kind_t kind, uint64_t t, int on)
{
    for (size_t i = from; i < n_log && i < LOG_CAP; i++)
        if (LOG[i].kind == kind && LOG[i].t >= t && (on < 0 || LOG[i].on == (on != 0))) return (long)i;
    return -1;
}

static size_t vd_edges(uint64_t from, uint64_t to)   /* VD edges in ]from, to] */
{
    size_t n = 0;
    for (size_t i = 0; i < n_vd; i++) n += VD_EDGES[i] > from && VD_EDGES[i] <= to;
    return n;
}

static bool rails_off(void)
{
    const phy_sim_wires_t *w = phy_sim_wires();
    return !w->rail[BSK_RAIL_LOGIC] && !w->rail[BSK_RAIL_MOTOR];
}

/* Start-up: the lines at rest until both rails are established, then the VD, the lines driven, BODY_CS low, TXD
 * routed before the first frame, the 0x01; no VD edge before the rails. The lines rule (above), at start-up. */
static void t_lines_boot(void)
{
    const phy_sim_wires_t *w = phy_sim_wires();
    uint64_t tp;
    long il, iv, is;
    printf("start-up: lines at rest until the rails are up, then the VD, the lines, BODY_CS low; TXD routed before the 0x01\n");
    bench();
    CHECK(status().session_state == SESSION_OFF && rest_all() && rails_off(),
          "OFF at board start-up: TXD, BODY_CS and VD at rest, rails cut");
    mount();
    run_for(4000 * MS);
    CHECK(status().session_state == SESSION_READY, "READY");
    tp = entered(SESSION_POWERING, 0);
    il = act_from(0, A_LINES, 0, -1);
    CHECK(il >= 0 && LOG[il].on && LOG[il].t == tp + LOGIC_UP_US,
          "lines driven 100 ms after POWERING: logic rail, 50 ms, motor rail, 50 ms");
    iv = act_from(0, A_VD, 0, -1);
    CHECK(iv >= 0 && iv < il && LOG[iv].hz == 60 && LOG[iv].t == LOG[il].t && il + 1 < (long)n_log &&
              LOG[il + 1].kind == A_BODY_CS && !LOG[il + 1].on,
          "at the same instant, the order of S_RAIL_MOTOR: the VD, the lines, then BODY_CS low");
    is = act_from(0, A_SEND, 0, -1);
    CHECK(is > il && LOG[is].frame.msg[0] == 0x01, "TXD routed before the first frame, the 0x01");
    CHECK(vd_edges(0, tp + LOGIC_UP_US) == 0, "no VD edge before the rails are up");
    CHECK(w->txd == PHY_SIM_HIGH && w->body_cs == PHY_SIM_LOW && w->vd == PHY_SIM_HIGH,
          "READY: TXD high (UART at rest), BODY_CS low, VD running");
}

/* OFF, reached by a D2 drop then by p0 (CMD_DETACH): the lines released and the rails cut on entering it, and still
 * at rest, without a VD edge, 5 s later, D2 present. The lines rule (above), in OFF. */
static void t_lines_off(void)
{
    uint64_t toff;
    printf("OFF: lines at rest, D2 dropping then p0 (CMD_DETACH)\n");
    ready();
    d2(false);
    run_for(400 * MS);
    toff = entered(SESSION_OFF, 0);
    CHECK(status().session_state == SESSION_OFF && rest_all() && rails_off(),
          "D2 dropped: OFF, TXD, BODY_CS and VD at rest, rails cut");
    CHECK(act_from(0, A_LINES, toff, 0) >= 0 && LOG[act_from(0, A_LINES, toff, 0)].t == toff, "lines released on entering OFF");
    run_for(5000 * MS);
    CHECK(rest_all() && rails_off() && vd_edges(toff, phy_sim_now()) == 0, "5 s later: still at rest, no VD edge");
    ready();
    CHECK(!rest_all(), "READY again: lines driven");
    toff = phy_sim_now();
    CHECK(accepted_then(cmd(CMD_DETACH, 0), ACK_COMPLETED, E_OK, NULL) && status().session_state == SESSION_OFF,
          "p0 (CMD_DETACH): OFF");
    CHECK(rest_all() && rails_off(), "p0: TXD, BODY_CS and VD at rest, rails cut");
    run_for(5000 * MS);
    CHECK(rest_all() && rails_off() && vd_edges(toff, phy_sim_now()) == 0, "5 s later, D2 present: still at rest");
}

/* Recovery never cuts the rails (by design): it waits 3 s then restarts from POWERING; no rail cut, no line at rest, no
 * VD stopped, at any instant. */
static void t_lines_recovering(void)
{
    uint64_t tr, tp;
    size_t from;
    printf("RECOVERING, without cut: lines driven, VD running, rails never cut, POWERING 3 s later\n");
    bench();
    L.f.silent = true;
    mount();
    while (status().session_state != SESSION_RECOVERING && phy_sim_now() < T0 + 5000 * MS) run_for(1 * MS);
    tr = entered(SESSION_RECOVERING, 0);
    from = n_log;
    run_to(tr + P.retry_wait_ms * MS + 500 * MS);
    tp = entered(SESSION_POWERING, tr);
    CHECK(tr != 0 && tp == tr + P.retry_wait_ms * MS, "POWERING 3 s after RECOVERING");
    CHECK(act_from(from, A_RAIL, 0, 0) < 0 && act_from(from, A_LINES, 0, 0) < 0, "no rail cut, no line put at rest");
    for (long i = act_from(from, A_VD, 0, -1); i >= 0; i = act_from((size_t)i + 1, A_VD, 0, -1))
        CHECK(LOG[i].hz == 60, "the VD never stopped");
    CHECK(vd_edges(tr, tp + LOGIC_UP_US) > 0 && !rest_all() && rails_up() && phy_sim_wires()->vd == PHY_SIM_HIGH,
          "the VD runs during the resume, lines driven, rails up");
}

/* ─────────────────────────── MOTION and the command box ─────────────────────────── */

static const uint8_t MV_FULL[] = {MOTION_COMMANDED, MOTION_MOVING, MOTION_SETTLING, MOTION_ARRIVED};

/* A goto within the range: one 0x1D, 1D 20 4E 00 00 for 20000, attached to the 0x04; the AF bit on 30 pairs; MOTION
 * COMMANDED, MOVING, SETTLING, ARRIVED; ACK_COMPLETED with the published position the fake 135's own. */
static void t_goto(void)
{
    static const uint8_t m1d_ok[] = {0x1D, 0x20, 0x4E, 0x00, 0x00};
    uint8_t m1d[5] = {0};
    size_t from, m0;
    uint32_t q;
    printf("goto within the range: 0x1D on the 0x04, AF bit 30 pairs, COMMANDED, MOVING, SETTLING, ARRIVED\n");
    ready();
    from = n_log;
    m0 = n_mchg;
    q = cmd(CMD_FOCUS_GOTO, 20000);
    CHECK(ack_of(q, 0) && ack_of(q, 0)->a.result == ACK_ACCEPTED && status().motion_state == MOTION_COMMANDED,
          "ACK_ACCEPTED, COMMANDED on submission");
    run_for(3000 * MS);
    CHECK(count_1d(from, m1d) == 1 && !memcmp(m1d, m1d_ok, 5), "one 0x1D, 1D 20 4E 00 00, attached to the 0x04");
    CHECK(count_af(from) == 30, "AF bit on 30 pairs (%zu)", count_af(from));
    CHECK(motion_seq(m0, MV_FULL, 4), "COMMANDED, MOVING, SETTLING, ARRIVED (%zu changes)", n_mchg - m0);
    CHECK(accepted_then(q, ACK_COMPLETED, E_OK, NULL), "ACK_COMPLETED");
    CHECK(status().focus_position == 20000 && status().focus_position == l135_position(&L) && status().position_valid,
          "position read = target (%d)", (int)status().focus_position);
    CHECK(status().session_state == SESSION_READY && !any_40() && lens_clean() && bsk_bench_refused() == refused0,
          "READY; no 0x40, no refusal, nothing outside the model");
}

/* By design, the pair at the NEX-7's phase (7_Docs/E-Mount/protocol.md § 6.2: 8.59 and 10.12 ms on a published
 * capture), the 0x03 at t + 8.6 ms and the 0x04 at t + 10.1 ms after each VD edge at t, to the microsecond on the bench
 * (the bench advances to the instants the session asks for, bsk_session_next), one pair per edge, a single sequence
 * number, nothing between them. During a goto too: the 0x1D behind the 0x04, under the 0x03's number. */
#define PAIR03 8600u
#define PAIR04 10100u

static void t_pair_phase(void)
{
    uint64_t t0;
    size_t pairs = 0, bad = 0, n1d = 0;
    printf("the 0x03/0x04 pair: 0x03 at t + 8.6 ms, 0x04 at t + 10.1 ms after the VD edge at t, nothing between them\n");
    ready();
    t0 = phy_sim_now();
    (void)cmd(CMD_FOCUS_GOTO, 20000);
    run_for(1000 * MS);
    for (size_t v = 0; v + 1 < n_vd; v++) {
        long i03, i04;
        if (VD_EDGES[v + 1] <= t0) continue;     /* the submission's frame included */
        i03 = -1;
        for (size_t i = 0; i < n_log && i < LOG_CAP; i++)
            if (LOG[i].kind == A_SEND && LOG[i].t >= VD_EDGES[v] && LOG[i].t < VD_EDGES[v + 1] && LOG[i].frame.msg[0] == 0x03) {
                i03 = (long)i;
                break;
            }
        i04 = i03 >= 0 && (size_t)i03 + 1 < n_log ? i03 + 1 : -1;
        pairs++;
        if (i03 < 0 || i04 < 0 || LOG[i04].kind != A_SEND || LOG[i04].frame.msg[0] != 0x04 ||
            LOG[i03].t != VD_EDGES[v] + PAIR03 || LOG[i04].t != VD_EDGES[v] + PAIR04 ||
            LOG[i03].frame.seq != LOG[i04].frame.seq || count_sent(VD_EDGES[v], VD_EDGES[v + 1], 0x03) != 1 ||
            count_sent(VD_EDGES[v], VD_EDGES[v + 1], 0x04) != 1) {
            if (!bad++)
                printf("    edge %llu µs: 0x03 at %lld, 0x04 at %lld\n", (unsigned long long)VD_EDGES[v],
                       i03 >= 0 ? (long long)(LOG[i03].t - VD_EDGES[v]) : -1LL,
                       i04 >= 0 ? (long long)(LOG[i04].t - VD_EDGES[v]) : -1LL);
            continue;
        }
        for (long i = i03 + 1; i < i04; i++) bad += LOG[i].kind == A_SEND;
        n1d += LOG[i04].frame.len == 19 && LOG[i04].frame.msg[14] == 0x1D;
    }
    CHECK(pairs >= 59 && bad == 0, "%zu edges, each with its pair at +8600 and +10100 µs, one number, nothing between; %zu deviation(s)",
          pairs, bad);
    CHECK(n1d == 1, "the goto's 0x1D behind a loop 0x04, at its phase (%zu)", n1d);
    CHECK(status().focus_position == 20000 && lens_clean(), "the goto arrives (%d)", (int)status().focus_position);
}

/* Two gotos to the low applied limit. The second, a target equal to the position, still sends its 0x1D, and the
 * lens's 1D 00 takes MOTION from COMMANDED to SETTLING, then ARRIVED, without MOVING or STALLED: a goto in place is
 * completed by the ack, never judged stalled for a motion that does not come. */
static void t_goto_twice(void)
{
    static const uint8_t mv_settle[] = {MOTION_COMMANDED, MOTION_SETTLING, MOTION_ARRIVED};
    size_t m0, from;
    uint32_t q1, q2;
    printf("goto to the low limit twice: ARRIVED, then COMMANDED -> SETTLING on the ack 1D 00\n");
    ready();
    m0 = n_mchg;
    q1 = cmd(CMD_FOCUS_GOTO, LIM_MIN);
    run_for(3000 * MS);
    CHECK(accepted_then(q1, ACK_COMPLETED, E_OK, NULL) && motion_seq(m0, MV_FULL, 4), "the first: ARRIVED");
    CHECK(status().focus_position == l135_position(&L) && status().focus_position == LIM_MIN,
          "at the low limit (%d)", (int)status().focus_position);
    m0 = n_mchg;
    from = n_log;
    q2 = cmd(CMD_FOCUS_GOTO, LIM_MIN);
    run_for(3000 * MS);
    CHECK(count_1d(from, NULL) == 1, "the second 0x1D goes out");
    CHECK(motion_seq(m0, mv_settle, 3), "the second: COMMANDED, SETTLING, ARRIVED, without MOVING or STALLED (%zu)",
          n_mchg - m0);
    CHECK(accepted_then(q2, ACK_COMPLETED, E_OK, NULL), "ACK_COMPLETED");
}

/* A target outside the applied limits is refused before transmission, E_LIMIT; the applied limits, 5 steps inside
 * those published by the 0x06, are accepted, the published ones refused. */
static void t_goto_limit(void)
{
    int32_t p;
    size_t from;
    uint32_t q;
    printf("target outside the 0x06 limits narrowed by 5 steps: E_LIMIT, no 0x1D; both narrowed limits accepted\n");
    ready();
    p = status().focus_position;
    from = n_log;
    CHECK(rejected(cmd(CMD_FOCUS_GOTO, MODEL_MIN), E_LIMIT), "goto to the published low limit: E_LIMIT");
    CHECK(rejected(cmd(CMD_FOCUS_GOTO, MODEL_MAX), E_LIMIT), "goto to the published high limit: E_LIMIT");
    CHECK(rejected(cmd(CMD_FOCUS_GOTO, LIM_MIN - 1), E_LIMIT), "goto low limit + 4: E_LIMIT");
    CHECK(rejected(cmd(CMD_FOCUS_GOTO, LIM_MAX + 1), E_LIMIT), "goto high limit - 4: E_LIMIT");
    CHECK(rejected(cmd(CMD_FOCUS_GOTO, 0), E_LIMIT) && rejected(cmd(CMD_FOCUS_GOTO, 65535), E_LIMIT), "0 and 65535: E_LIMIT");
    CHECK(rejected(cmd(CMD_FOCUS_GOTO, -1), E_LIMIT), "goto -1: E_LIMIT");
    CHECK(rejected(cmd(CMD_FOCUS_GOTO, 65536), E_LIMIT), "goto 65536: E_LIMIT");
    CHECK(rejected(cmd(CMD_FOCUS_MOVE, LIM_MIN - 1 - p), E_LIMIT), "relative below the low limit: E_LIMIT");
    CHECK(rejected(cmd(CMD_FOCUS_MOVE, LIM_MAX + 1 - p), E_LIMIT), "relative beyond the high limit: E_LIMIT");
    CHECK(rejected(cmd(CMD_FOCUS_MOVE, INT32_MAX), E_LIMIT), "relative INT32_MAX: E_LIMIT, without overflow");
    run_for(500 * MS);
    CHECK(count_1d(from, NULL) == 0 && status().motion_state == MOTION_IDLE && status().focus_position == p,
          "no 0x1D, motion at rest, position unchanged");
    q = cmd(CMD_FOCUS_GOTO, LIM_MAX);
    run_for(4000 * MS);
    CHECK(accepted_then(q, ACK_COMPLETED, E_OK, NULL) && status().focus_position == LIM_MAX,
          "the published high limit - 5 accepted: ARRIVED at %d (%d)", LIM_MAX, (int)status().focus_position);
    q = cmd(CMD_FOCUS_MOVE, LIM_MIN - LIM_MAX);
    run_for(4000 * MS);
    CHECK(accepted_then(q, ACK_COMPLETED, E_OK, NULL) && status().focus_position == LIM_MIN,
          "relative up to the published low limit + 5 accepted: ARRIVED at %d (%d)", LIM_MIN, (int)status().focus_position);
}

/* A relative move is a goto to the read position ± n: +500, then -700, each completed at its target. */
static void t_move(void)
{
    int32_t p;
    uint32_t q;
    printf("relative: the read position ± n, then like a goto\n");
    ready();
    p = status().focus_position;
    q = cmd(CMD_FOCUS_MOVE, 500);
    run_for(2000 * MS);
    CHECK(accepted_then(q, ACK_COMPLETED, E_OK, NULL) && status().focus_position == p + 500, "+500: %d", (int)status().focus_position);
    q = cmd(CMD_FOCUS_MOVE, -700);
    run_for(2000 * MS);
    CHECK(accepted_then(q, ACK_COMPLETED, E_OK, NULL) && status().focus_position == p - 200, "-700: %d", (int)status().focus_position);
}

/* q during a goto: a lone 0x1C at once; the goto ends ACK_FAILED E_ABORTED, MOTION ABORTED, the stop ACK_COMPLETED;
 * neither 0x1D nor AF bit afterwards; READY, stopped short of the target. A stop cancels the goto, it does not
 * delay it. */
static void t_stop_goto(void)
{
    size_t from;
    uint32_t g, q;
    uint64_t ts;
    printf("q during a goto: 0x1C, the goto ABORTED (E_ABORTED), the stop ACK_COMPLETED, no more 0x1D\n");
    ready();
    g = cmd(CMD_FOCUS_GOTO, 30000);
    run_for(150 * MS);
    CHECK(status().motion_state == MOTION_MOVING, "MOVING");
    from = n_log;
    ts = phy_sim_now();
    q = cmd(CMD_FOCUS_STOP, 0);
    CHECK(n_acks >= 3 && ACKS[n_acks - 3].a.seq == q && ACKS[n_acks - 3].a.result == ACK_ACCEPTED && ACKS[n_acks - 2].a.seq == g &&
              ACKS[n_acks - 2].a.result == ACK_FAILED && ACKS[n_acks - 2].a.reason == E_ABORTED &&
              ACKS[n_acks - 1].a.seq == q && ACKS[n_acks - 1].a.result == ACK_COMPLETED,
          "stop ACCEPTED, goto ACK_FAILED E_ABORTED, stop ACK_COMPLETED");
    CHECK(from < n_log && LOG[from].kind == A_SEND && LOG[from].frame.msg[0] == 0x1C && LOG[from].frame.len == 1 && LOG[from].t == ts,
          "0x1C sent alone, at once");
    CHECK(status().motion_state == MOTION_ABORTED, "ABORTED");
    run_for(1000 * MS);
    CHECK(count_1d(from, NULL) == 0 && count_af(from) == 0, "no more 0x1D, no more AF bit");
    CHECK(status().session_state == SESSION_READY && status().focus_position < 30000, "READY, stopped before the target (%d)",
          (int)status().focus_position);
    CHECK(bsk_bench_refused() == refused0 && lens_clean(), "no refusal, nothing outside the model");
}

/* q in READY without motion still sends its 0x1C, and nothing else; ACK_COMPLETED. A stop is never skipped on the
 * board's belief that the lens is at rest. */
static void t_stop_ready(void)
{
    size_t from;
    uint32_t q;
    printf("q in READY without motion: 0x1C all the same, ACK_COMPLETED\n");
    ready();
    from = n_log;
    q = cmd(CMD_FOCUS_STOP, 0);
    CHECK(accepted_then(q, ACK_COMPLETED, E_OK, NULL), "ACK_ACCEPTED, ACK_COMPLETED");
    CHECK(from < n_log && LOG[from].kind == A_SEND && LOG[from].frame.msg[0] == 0x1C && n_log == from + 1, "0x1C sent, nothing else");
}

/* q in POWERING: there is no link yet, nothing is sent, ACK_COMPLETED; the start-up goes on to READY without a
 * 0x1C. */
static void t_stop_powering(void)
{
    size_t from;
    uint32_t q;
    printf("q in POWERING: nothing sent, ACK_COMPLETED\n");
    bench();
    mount();
    run_for(320 * MS);
    CHECK(status().session_state == SESSION_POWERING, "POWERING");
    from = n_log;
    q = cmd(CMD_FOCUS_STOP, 0);
    CHECK(accepted_then(q, ACK_COMPLETED, E_OK, NULL) && n_log == from, "ACK_COMPLETED, nothing sent");
    run_for(4000 * MS);
    CHECK(status().session_state == SESSION_READY && count_sent_from(from, 0x1C) == 0,
          "the start-up continues, READY (no 0x1C: neither the stop nor a driver's homing)");
}

/* One command in flight at a time: during a goto, goto, relative move, CMD_ATTACH, CMD_DETACH, CMD_CLEAR_FAULT,
 * CMD_SET_MARK and CMD_APERTURE_SET are refused E_BUSY and the goto finishes intact; the same commands are served once
 * it is over. */
static void t_busy(void)
{
    uint32_t g;
    printf("during a goto: goto, CMD_ATTACH, CMD_DETACH, CMD_CLEAR_FAULT, CMD_APERTURE_SET: E_BUSY (M2)\n");
    ready();
    g = cmd(CMD_FOCUS_GOTO, 25000);
    run_for(50 * MS);
    CHECK(rejected(cmd(CMD_FOCUS_GOTO, 20000), E_BUSY), "goto: E_BUSY (M2)");
    CHECK(rejected(cmd(CMD_FOCUS_MOVE, 10), E_BUSY), "relative: E_BUSY");
    CHECK(rejected(cmd(CMD_ATTACH, 0), E_BUSY), "CMD_ATTACH: E_BUSY");
    CHECK(rejected(cmd(CMD_DETACH, 0), E_BUSY), "CMD_DETACH: E_BUSY");
    CHECK(rejected(cmd(CMD_CLEAR_FAULT, 0), E_BUSY), "CMD_CLEAR_FAULT: E_BUSY");
    CHECK(rejected(cmd(CMD_SET_MARK, 0), E_BUSY), "CMD_SET_MARK: E_BUSY");
    CHECK(rejected(cmd(CMD_APERTURE_SET, 0x14F9), E_BUSY), "CMD_APERTURE_SET: E_BUSY (one command in flight at a time)");
    run_for(3000 * MS);
    CHECK(accepted_then(g, ACK_COMPLETED, E_OK, NULL) && status().focus_position == 25000, "the goto finishes, intact");
    CHECK(accepted_then(cmd(CMD_SET_MARK, BSK_MARK_HERE), ACK_COMPLETED, E_OK, NULL) && status().mark_valid &&
              status().mark_position == 25000,
          "CMD_SET_MARK: served, finished at once, the mark at 25000");
    CHECK(accepted_then(cmd(CMD_CLEAR_MARK, 0), ACK_COMPLETED, E_OK, NULL) && !status().mark_valid,
          "CMD_CLEAR_MARK: served, no more mark");
    CHECK(accepted_then(cmd(CMD_APERTURE_SET, 0x14F9), ACK_COMPLETED, E_OK, NULL),
          "CMD_APERTURE_SET: served, finished at once (the fake 135 publishes its range in the 0x08)");
    CHECK(accepted_then(cmd(CMD_CLEAR_FAULT, 0), ACK_COMPLETED, E_OK, NULL) && status().session_state == SESSION_READY,
          "CMD_CLEAR_FAULT outside FAULT: ACK_COMPLETED, no effect");
}

/* The barrel button of the fake 135 (l135_inputs_t, offset 64 of the 0x05, bit 3), decided on release: a 2 s press
 * sets the mark at the current position, with the direction of the goto that led there (increasing, from the startup
 * position), stored under the 135's key (01030800bf087, computed by hand); a 300 ms press goes there, through the
 * host's box under BSK_SEQ_BOARD; a 4.5 s press does nothing. */
static void t_button(void)
{
    uint32_t v = 0, w0;
    bsk_status_t s;
    printf("barrel button: long -> the mark here, direction included; short -> go there; 4 s or more -> nothing\n");
    ready();
    CHECK(status().focus_position < 25000, "READY below 25000 (%ld): the goto is increasing", (long)status().focus_position);
    (void)cmd(CMD_FOCUS_GOTO, 25000);
    run_for(3000 * MS);
    L.in.button = true;
    run_for(2000 * MS);
    L.in.button = false;
    run_for(100 * MS);
    s = status();
    CHECK(s.mark_valid && s.mark_position == 25000 && store_sim_peek("01030800bf087", &v) && v == (25000u | 1u << 16),
          "2 s press at 25000: the mark, increasing direction, 0x161A8 (0x%X)", v);
    CHECK(acks_of(BSK_SEQ_BOARD) == 0 && s.focus_position == 25000, "no goto");
    (void)cmd(CMD_FOCUS_GOTO, 20000);
    run_for(3000 * MS);
    CHECK(status().focus_position == 20000, "at 20000");
    L.in.button = true;
    run_for(300 * MS);
    L.in.button = false;
    run_for(3000 * MS);
    s = status();
    CHECK(accepted_then(BSK_SEQ_BOARD, ACK_COMPLETED, E_OK, NULL) && s.motion_state == MOTION_ARRIVED &&
              s.focus_position == 25000 && s.mark_position == 25000,
          "300 ms press: the button's goto, arrived at 25000, as is; its acks under BSK_SEQ_BOARD");
    (void)cmd(CMD_FOCUS_GOTO, 20000);
    run_for(3000 * MS);
    w0 = g_store_sim.writes;
    L.in.button = true;
    run_for(4500 * MS);
    L.in.button = false;
    run_for(3000 * MS);
    s = status();
    CHECK(s.focus_position == 20000 && s.mark_position == 25000 && g_store_sim.writes == w0 && acks_of(BSK_SEQ_BOARD) == 2,
          "4.5 s press: nothing, neither goto nor mark");
}

/* CMD_DETACH holds OFF despite D2 present, nothing on the wire; CMD_ATTACH completes at once and starts POWERING,
 * then READY. After a second CMD_DETACH and a D2 drop, CMD_ATTACH with D2 absent stays in OFF, and D2's return
 * starts POWERING: the hold of CMD_DETACH lasts until CMD_ATTACH, not beyond. */
static void t_detach_attach(void)
{
    size_t from;
    uint32_t q;
    printf("CMD_DETACH: OFF held despite D2; CMD_ATTACH: ACK_COMPLETED at once, POWERING, READY\n");
    ready();
    q = cmd(CMD_DETACH, 0);
    CHECK(accepted_then(q, ACK_COMPLETED, E_OK, NULL) && status().session_state == SESSION_OFF, "OFF, ACK_COMPLETED");
    from = n_log;
    run_for(5000 * MS);
    CHECK(status().session_state == SESSION_OFF && quiet_from(from), "5 s, D2 present: still OFF, nothing on the wire");
    q = cmd(CMD_ATTACH, 0);
    CHECK(accepted_then(q, ACK_COMPLETED, E_OK, NULL), "CMD_ATTACH: ACK_COMPLETED at once");
    run_for(1 * MS);
    CHECK(entered(SESSION_POWERING, phy_sim_now() - 1 * MS) != 0, "POWERING");
    run_for(4000 * MS);
    CHECK(status().session_state == SESSION_READY, "READY");
    q = cmd(CMD_FOCUS_GOTO, 20000);
    CHECK(ack_of(q, 0) && ack_of(q, 0)->a.result == ACK_ACCEPTED && status().motion_state == MOTION_COMMANDED, "served");
    run_for(3000 * MS);
    q = cmd(CMD_DETACH, 0);
    CHECK(accepted_then(q, ACK_COMPLETED, E_OK, NULL) && status().session_state == SESSION_OFF, "CMD_DETACH again: OFF");
    d2(false);
    run_for(400 * MS);
    q = cmd(CMD_ATTACH, 0);
    CHECK(accepted_then(q, ACK_COMPLETED, E_OK, NULL) && status().session_state == SESSION_OFF, "CMD_ATTACH, D2 absent: OFF");
    d2(true);
    run_for(301 * MS);
    CHECK(status().session_state == SESSION_POWERING, "D2 returns: POWERING, the CMD_DETACH hold is lifted");
}

/* During a start-up (IDENTIFYING), CMD_DETACH is refused E_BUSY without effect, and CMD_ATTACH completes at once by
 * restarting the start-up in POWERING, which then reaches READY. */
static void t_attach_restart(void)
{
    uint64_t t;
    uint32_t q;
    printf("CMD_ATTACH during a start-up: ACK_COMPLETED, the start-up restarts in POWERING\n");
    bench();
    mount();
    while (status().session_state != SESSION_IDENTIFYING && phy_sim_now() < T0 + 3000 * MS) run_for(1 * MS);
    t = phy_sim_now();
    CHECK(rejected(cmd(CMD_DETACH, 0), E_BUSY) && status().session_state == SESSION_IDENTIFYING,
          "CMD_DETACH during a start-up: E_BUSY, no effect (control.c:154)");
    q = cmd(CMD_ATTACH, 0);
    CHECK(accepted_then(q, ACK_COMPLETED, E_OK, NULL) && status().session_state == SESSION_POWERING,
          "IDENTIFYING -> POWERING, ACK_COMPLETED");
    run_for(5000 * MS);
    CHECK(entered(SESSION_READY, t) != 0 && status().session_state == SESSION_READY, "then READY");
}

/* CMD_ATTACH with D2 absent: ACK_COMPLETED, OFF, nothing on the wire; in OFF a goto is refused E_BUSY and q
 * completes without sending anything; the lens mounted, POWERING. Without D2 there is no lens to speak to. */
static void t_attach_no_d2(void)
{
    size_t from;
    uint32_t q;
    printf("CMD_ATTACH, D2 absent: ACK_COMPLETED, OFF, no frame; D2 present afterwards: POWERING\n");
    bench();
    from = n_log;
    q = cmd(CMD_ATTACH, 0);
    CHECK(accepted_then(q, ACK_COMPLETED, E_OK, NULL) && status().session_state == SESSION_OFF, "ACK_COMPLETED, OFF");
    run_for(3000 * MS);
    CHECK(status().session_state == SESSION_OFF && quiet_from(from), "3 s: OFF, nothing on the wire");
    CHECK(rejected(cmd(CMD_FOCUS_GOTO, 20000), E_BUSY), "goto in OFF: E_BUSY");
    q = cmd(CMD_FOCUS_STOP, 0);
    CHECK(accepted_then(q, ACK_COMPLETED, E_OK, NULL) && quiet_from(from), "q in OFF: ACK_COMPLETED, nothing sent");
    mount();
    run_for(301 * MS);
    CHECK(status().session_state == SESSION_POWERING, "D2 present: POWERING");
}

/* From FAULT (lens silent, 4 failures), with the fake 135 still silent: the attempt restarts with a counter at zero,
 * i.e. four attempts before the next FAULT. */
static size_t tries_to_fault(void)
{
    size_t from = n_log;
    run_for(30000 * MS);
    CHECK(status().session_state == SESSION_FAULT && status().last_error == E_LOST, "FAULT again, E_LOST");
    return count_sent_from(from, 0x01);
}

/* Leaving FAULT. In FAULT a goto is refused with the fault's reason and q completes without sending anything.
 * CMD_CLEAR_FAULT goes to OFF, the error forgotten, then POWERING at the same instant (D2 present); CMD_ATTACH goes to
 * POWERING at once. Either way the failure counter restarts at zero: four attempts, 24 0x01, before the next FAULT.
 * A lens that answers again reaches READY; CMD_DETACH in FAULT holds OFF. */
static void t_fault(void)
{
    uint32_t q;
    size_t n, from;
    uint64_t tc;
    printf("from FAULT: CMD_CLEAR_FAULT (OFF then POWERING) and CMD_ATTACH (POWERING), counter at zero, READY\n");
    bench();
    L.f.silent = true;
    mount();
    run_for(30000 * MS);
    CHECK(status().session_state == SESSION_FAULT && status().last_error == E_LOST, "silent: FAULT, E_LOST");
    CHECK(rejected(cmd(CMD_FOCUS_GOTO, 20000), E_LOST), "goto in FAULT: refused with the FAULT's reason");
    from = n_log;
    q = cmd(CMD_FOCUS_STOP, 0);
    CHECK(accepted_then(q, ACK_COMPLETED, E_OK, NULL) && n_log == from, "q in FAULT: ACK_COMPLETED, nothing sent");

    tc = phy_sim_now();
    q = cmd(CMD_CLEAR_FAULT, 0);
    CHECK(accepted_then(q, ACK_COMPLETED, E_OK, NULL) && status().session_state == SESSION_OFF &&
              status().last_error == E_OK,
          "CMD_CLEAR_FAULT: OFF, error forgotten, ACK_COMPLETED on arrival in OFF");
    run_for(1 * MS);
    CHECK(entered(SESSION_POWERING, tc) == tc, "then POWERING at the same instant (D2 present: OFF not held)");
    n = tries_to_fault();
    CHECK(n == 24, "counter at zero: four attempts of six 0x01 before the next FAULT (%zu)", n);

    q = cmd(CMD_ATTACH, 0);
    CHECK(accepted_then(q, ACK_COMPLETED, E_OK, NULL) && status().session_state == SESSION_POWERING &&
              status().last_error == E_OK,
          "CMD_ATTACH in FAULT: POWERING at once, ACK_COMPLETED");
    n = tries_to_fault();
    CHECK(n == 24, "counter at zero: four attempts of six 0x01 (%zu)", n);

    L.f.silent = false;
    q = cmd(CMD_ATTACH, 0);
    run_for(5000 * MS);
    CHECK(status().session_state == SESSION_READY, "the fake 135 replies: CMD_ATTACH -> READY");

    L.f.silent = true;
    run_for(40000 * MS);
    CHECK(status().session_state == SESSION_FAULT, "mute again: FAULT");
    L.f.silent = false;
    q = cmd(CMD_CLEAR_FAULT, 0);
    CHECK(status().session_state == SESSION_OFF, "CMD_CLEAR_FAULT: OFF");
    run_for(5000 * MS);
    CHECK(status().session_state == SESSION_READY, "then POWERING, READY");

    L.f.silent = true;
    run_for(40000 * MS);
    CHECK(status().session_state == SESSION_FAULT, "mute again: FAULT");
    q = cmd(CMD_DETACH, 0);
    from = n_log;
    run_for(3000 * MS);
    CHECK(accepted_then(q, ACK_COMPLETED, E_OK, NULL) && status().session_state == SESSION_OFF && quiet_from(from),
          "CMD_DETACH in FAULT: OFF held, nothing on the wire");
    CHECK(bsk_bench_refused() == refused0, "no frame refused by bench_core");
}

/* D2 drops during a goto: the goto ends ACK_FAILED E_ABORTED at the cut, 2 ms after the drop; OFF, MOTION
 * forgotten, no 0x1D afterwards. A command in flight always gets its final ack, even when the lens goes. */
static void t_d2_goto(void)
{
    size_t from;
    uint32_t g;
    uint64_t td, tf;
    printf("D2 drops during a goto: ACK_FAILED (E_ABORTED), OFF, no more 0x1D\n");
    ready();
    g = cmd(CMD_FOCUS_GOTO, 30000);
    run_for(100 * MS);
    td = phy_sim_now();
    d2(false);
    from = n_log;
    run_for(1000 * MS);
    CHECK(accepted_then(g, ACK_FAILED, E_ABORTED, &tf) && tf == td + DROP,
          "ACK_FAILED, E_ABORTED, at the cut, 2 ms after the drop");
    CHECK(status().session_state == SESSION_OFF && status().motion_state == MOTION_IDLE, "OFF, motion forgotten");
    CHECK(count_1d(from, NULL) == 0, "no more 0x1D");
}

/* ─────────────────────────── the XDETECT interlock ─────────────────────────── */

/* The last A_RAIL switched on since `from`: refused? -1 if there is none. */
static int rail_on_refused(size_t from)
{
    long i, last = -1;
    for (i = act_from(from, A_RAIL, 0, 1); i >= 0; i = act_from((size_t)i + 1, A_RAIL, 0, 1)) last = i;
    return last < 0 ? -1 : LOG[last].refused;
}

/* XDETECT drops in READY, a goto in flight: nothing is cut 2 ms minus 1 µs after the drop; at 2 ms the PHY itself
 * cuts the rails and puts the lines at rest, before any SESSION step; OFF at the next step, dated at the cut; the goto
 * ends ACK_FAILED E_ABORTED; 5 s later, still at rest. The cut does not wait for the session: the interlock lives in
 * the PHY. */
static void t_xdetect(void)
{
    uint32_t g;
    uint64_t td, tf;
    size_t from;
    printf("XDETECT drops, READY, goto in flight: cut in the PHY 2 ms later, OFF at the next step, goto finished\n");
    ready();
    g = cmd(CMD_FOCUS_GOTO, 30000);
    run_for(100 * MS);
    CHECK(status().motion_state == MOTION_MOVING && !rest_all() && rails_up(), "a goto in flight, everything on");
    td = phy_sim_now();
    phy_sim_d2(false);
    phy_sim_run(td + DROP - 1);
    CHECK(!rest_all() && rails_up() && status().session_state == SESSION_READY,
          "2 ms minus 1 µs after the drop: nothing cut");
    phy_sim_run(td + DROP);
    CHECK(rest_all() && rails_off() && status().session_state == SESSION_READY,
          "at 2 ms, in the PHY, before any SESSION step: rails cut, TXD, BODY_CS and VD at rest");
    td += DROP;
    run_for(100 * MS);
    CHECK(status().session_state == SESSION_OFF && entered(SESSION_OFF, td) == td, "OFF at the next step, at the instant of the cut");
    CHECK(accepted_then(g, ACK_FAILED, E_ABORTED, &tf) && tf == td && status().motion_state == MOTION_IDLE,
          "the command in flight finished: ACK_FAILED, E_ABORTED");
    from = n_log;
    run_for(5000 * MS);
    CHECK(quiet_from(from) && rest_all() && rails_off() && status().session_state == SESSION_OFF,
          "5 s later: OFF, nothing on the wire, everything at rest");
}

/* CMD_ATTACH (the letter `b`) submitted before SESSION has seen the drop: it powers back on, the interlock refuses. */
static void t_xdetect_attach(void)
{
    uint64_t td;
    size_t from;
    printf("XDETECT dropped: CMD_ATTACH before and after the SESSION step, nothing switches back on\n");
    ready();
    td = phy_sim_now() + DROP;
    phy_sim_d2(false);
    phy_sim_run(td);                                 /* the cut, 2 ms later */
    from = n_log;
    CHECK(accepted_then(cmd(CMD_ATTACH, 0), ACK_COMPLETED, E_OK, NULL) && status().session_state == SESSION_POWERING,
          "CMD_ATTACH before the step that sees the drop: POWERING, D2 still present for the SESSION");
    CHECK(rail_on_refused(from) == 1 && rest_all() && rails_off(), "the logic rail requested, refused by the lock: nothing switched on");
    run_to(td);
    CHECK(status().session_state == SESSION_OFF, "the next step: OFF");
    from = n_log;
    CHECK(accepted_then(cmd(CMD_ATTACH, 0), ACK_COMPLETED, E_OK, NULL) && status().session_state == SESSION_OFF,
          "CMD_ATTACH, D2 absent for the SESSION: OFF");
    run_for(5000 * MS);
    CHECK(quiet_from(from) && rail_on_refused(from) == -1 && rest_all() && rails_off() && status().session_state == SESSION_OFF,
          "5 s later: nothing requested, nothing on the wire, everything at rest");
    l135_power(&L, phy_sim_now(), true);
    d2(true);
    run_for(301 * MS);
    CHECK(status().session_state == SESSION_POWERING && rail_on_refused(from) == 0, "new insertion, 300 ms: POWERING, rail accepted");
}

/* The RECOVERING retry falls due at the instant of the drop, before SESSION reads it: the interlock refuses. */
static void t_xdetect_recovery(void)
{
    uint64_t tr, tp;
    size_t from;
    printf("XDETECT cut at the resume deadline: POWERING requested, rail refused, OFF\n");
    bench();
    L.f.silent = true;
    mount();
    while (status().session_state != SESSION_RECOVERING && phy_sim_now() < T0 + 5000 * MS) run_for(1 * MS);
    tr = entered(SESSION_RECOVERING, 0);
    tp = tr + P.retry_wait_ms * MS;
    run_to(tp - DROP);
    CHECK(tr != 0 && status().session_state == SESSION_RECOVERING, "mute lens: RECOVERING");
    phy_sim_d2(false);                               /* the cut at the recovery's deadline */
    phy_sim_run(tp);
    from = n_log;
    run_to(tp);
    CHECK(rail_on_refused(from) == 1 && act_from(from, A_RAIL, tp, 1) >= 0 && LOG[act_from(from, A_RAIL, tp, 1)].t == tp,
          "the resume deadline, before the drop in time order: the logic rail requested, refused");
    CHECK(status().session_state == SESSION_OFF && rest_all() && rails_off(), "then OFF: nothing switched on");
    run_for(5000 * MS);
    CHECK(status().session_state == SESSION_OFF && rail_on_refused(from) == 1 && rails_off(), "5 s later: still OFF");
}

/* The PHY event queue full behind the drop: the absence is seen anyway. The queue is filled with FAULT changes of a
 * rail, which go through it at any time: behind the cut, reception is closed (bsk_phy.h, bsk_phy_lines), and an
 * E_BUS does not enter it. */
static void t_xdetect_full(void)
{
    uint64_t td;
    printf("XDETECT dropped, PHY queue overflowed behind it: the SESSION goes to OFF\n");
    ready();
    td = phy_sim_now() + DROP;
    phy_sim_d2(false);
    phy_sim_run(td);                                 /* the cut, 2 ms later */
    for (int i = 0; i < 1100; i++) phy_sim_rail_fault(BSK_RAIL_MOTOR, i % 2 == 0);   /* EV_CAP = 1024: the oldest is dropped */
    run_to(td);
    CHECK(status().session_state == SESSION_OFF && entered(SESSION_OFF, td) == td, "OFF, at the instant of the cut");
}

/* ─────────────────────────── the journal ─────────────────────────── */

static char JL[4000][400];
static size_t n_jl;

/* The journal lines that left the ring since the last call. */
static size_t jdrain(void)
{
    char b[sizeof JL[0]];
    uint32_t g;
    size_t n;
    n_jl = 0;
    while ((n = bsk_journal_take(b, sizeof b - 1, &g)) > 0) {
        b[n] = 0;
        if (n_jl < sizeof JL / sizeof JL[0]) memcpy(JL[n_jl], b, n + 1);
        n_jl++;
    }
    return n_jl;
}

/* The index of the first line that starts with `pre` and contains `in` (NULL: nothing), from `from`; -1
 * otherwise. */
static long jfind(size_t from, const char *pre, const char *in)
{
    for (size_t i = from; i < n_jl && i < sizeof JL / sizeof JL[0]; i++)
        if (!strncmp(JL[i], pre, strlen(pre)) && (!in || strstr(JL[i], in))) return (long)i;
    return -1;
}

/* The frame type of a line "* rx|tx <t> F0 L L C S <type> …" (6th byte), -1 otherwise; `len`: its length. */
static int jtype_len(const char *l, unsigned *len)
{
    unsigned v[6];
    const char *p = strchr(l + 5, ' ');
    if (!p || sscanf(p, " %x %x %x %x %x %x", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) != 6 || v[0] != 0xF0) return -1;
    if (len) *len = v[1] | v[2] << 8;
    return (int)v[5];
}
static int jtype(const char *l) { return jtype_len(l, NULL); }

/* The journal under LOG ON: the SESSION transitions of the start-up in order, the first frame sent the 0x01 and the
 * first received its reply; under LOG ON, no 0x05, no lone 0x06, no loop pair, and no MOTION line at start-up; a goto's
 * 0x04 with its 1D, the 0x06 with its ack and the MOTION transitions; a PHY error as `* rx <t> err=bus`; nothing under
 * LOG OFF; the FAULT and RECOVERING transitions. Line formats: PROTOCOL.md § 3. */
static void t_journal(void)
{
    static const char *const boot[] = {"* session", "powering", "identifying", "ready"};
    long i, k;
    uint32_t q;
    int rx06 = 0, rx05 = 0, acked = 0;
    printf("log: the SESSION and MOTION transitions, the frames sent and received, the PHY errors\n");
    bench();
    bsk_journal_init(phy_sim_now);
    bsk_journal_set(true, false);
    mount();
    run_for(4000 * MS);
    jdrain();
    CHECK(status().session_state == SESSION_READY, "READY");
    for (k = 0, i = 1; i < 4; i++) {
        k = jfind((size_t)k, boot[0], boot[i]);
        CHECK(k >= 0, "'* session <t> %s', in order", boot[i]);
        if (k < 0) break;
    }
    i = jfind(0, "* tx ", NULL);
    CHECK(i >= 0 && jtype(JL[i]) == 0x01, "the first frame sent: the 0x01 ('%.40s')", i >= 0 ? JL[i] : "");
    i = jfind(0, "* rx ", NULL);
    CHECK(i >= 0 && jtype(JL[i]) == 0x01, "the first received: its reply");
    for (size_t j = 0; j < n_jl; j++) {
        unsigned n = 0;
        int t = strncmp(JL[j], "* rx ", 5) ? -1 : jtype_len(JL[j], &n);
        rx05 += t == 0x05;
        rx06 += t == 0x06 && n <= 40 + 8;
        acked += t == 0x06 && n > 40 + 8;
    }
    CHECK(rx05 == 0 && rx06 == 0 && jfind(0, "* tx ", " 04 00 00 19 81 ") < 0 && jfind(0, "* tx ", " 03 C2 2E ") < 0,
          "LOG ON: no 0x05, no lone 0x06, no loop pair");
    CHECK(acked == 0, "no 0x06 followed by an ack: neither goto nor driver's homing at start-up (%d)", acked);
    CHECK(jfind(0, "* motion ", NULL) < 0, "no MOTION line at start-up: it does not change (rest)");

    q = cmd(CMD_FOCUS_GOTO, 20000);
    run_for(3000 * MS);
    jdrain();
    CHECK(accepted_then(q, ACK_COMPLETED, E_OK, NULL), "the goto finishes");
    i = jfind(0, "* tx ", " 1D 20 4E 00 00 ");
    CHECK(i >= 0 && jtype(JL[i]) == 0x04, "* tx: the 0x04 carrying 1D 20 4E 00 00");
    for (i = jfind(0, "* rx ", NULL); i >= 0 && jtype(JL[i]) != 0x06; i = jfind((size_t)i + 1, "* rx ", NULL)) {}
    CHECK(i >= 0, "* rx: the 0x06 followed by the ack of the 0x1D");
    k = jfind(0, "* motion ", " commanded");
    CHECK(k >= 0 && jfind((size_t)k, "* motion ", " moving") > k && jfind((size_t)k, "* motion ", " settling") > k &&
              jfind((size_t)k, "* motion ", " arrived") > k,
          "* motion: commanded, moving, settling, arrived");

    phy_sim_bus_error();
    run_for(1 * MS);
    jdrain();
    CHECK(jfind(0, "* rx ", " err=bus") >= 0, "a PHY error: '* rx <t> err=bus'");

    bsk_journal_set(false, false);
    jdrain();
    q = cmd(CMD_FOCUS_GOTO, 25000);
    run_for(3000 * MS);
    CHECK(accepted_then(q, ACK_COMPLETED, E_OK, NULL) && jdrain() == 0, "LOG OFF: a goto leaves nothing any more (%zu)", n_jl);
    L.f.silent = true;
    run_for(3000 * MS);
    bsk_journal_set(true, false);
    run_for(30000 * MS);
    jdrain();
    CHECK(status().session_state == SESSION_FAULT && jfind(0, "* session ", " fault lost") >= 0, "* session <t> fault lost");
    CHECK(jfind(0, "* session ", " recovering") >= 0, "* session <t> recovering");
    bsk_journal_set(false, false);
    L.f.silent = false;
}

/* A malformed transmission injected into the simulated PHY (phy_sim_lens_raw), the fake 135 powered off and the
 * session in OFF, the lines driven by the test (phy_sim_mounted, bsk_phy_lines): reception is open only with the
 * lines driven (bsk_phy.h; closed, nothing comes up, t_rx_window); SESSION gives the error to the journal with its
 * bytes. The expected lines are written by hand: one byte every 13 µs (byte_us of the fake 135); discarded bytes
 * come up before the frame that follows them, or 20.001 ms after the last byte received (RX_STALE_US, more than
 * 20 ms), or by 4096. */
static const char R07[] = "F0 2B 00 02 00 07 01 03 70 01 00 01 05 00 00 08 00 00 00 00 00 60 92 86 5E 00 00 00 "
                          "00 00 00 00 00 00 00 00 00 00 00 00 8D 02 55";   /* full:12 */

/* The Sony FE 24-105 G's response to the 0x01: 7_Docs/E-Mount/traces/sony.txt line 11. */
static const char SONY01[] = "F0 29 00 02 00 01 FF 9F FF 5D EE 60 18 DE FF 0F F8 01 00 00 00 00 00 00 00 00 00 00 00 00 "
                             "00 00 00 00 00 00 00 00 71 07 55";

/* The four 64-byte chunks of a 256-byte dump: "<head> +<off>/256#<id>" and b[off..off+64) in hex, the same #id on
 * each (the first one's). */
static bool chunks_are(const char *head, const uint8_t *b)
{
    const char *h = n_jl ? strchr(JL[0], '#') : NULL;
    bool ok = n_jl >= 4 && h;
    for (size_t k = 0; ok && k < 4; k++) {
        char want[400];
        int w = snprintf(want, sizeof want, "%s +%zu/256%.*s", head, k * 64, (int)strcspn(h, " "), h);
        for (size_t x = 0; x < 64; x++) w += snprintf(want + w, sizeof want - (size_t)w, " %02X", b[k * 64 + x]);
        ok = !strcmp(JL[k], want);
        if (!ok) printf("  expected '%.100s'\n  got      '%.100s'\n", want, JL[k]);
    }
    return ok;
}

/* A slow ring, a rising edge every 37 ms, 81 edges (2.96 s), against the fake 135 (lens135.c, S12): offset 60 is a
 * flag, set by the edge, cleared by the received 0x04, published by the 0x05 of slot 0. The board counts the edges
 * that fall in the window "0x04 received -> next slot 0", and only those. The schedule, written by hand, in phase φ
 * within the VD frame (16666 µs, VD at 60 Hz):
 *   - slot 0 at φ = 2083 (one eighth of the frame at 60 Hz: 1 000 000 / 480 µs, samyang.md § 2.4);
 *   - the 0x04 received at φ = 10526: sent at 10100, BODY_CS 40 µs before the first byte (the simulated PHY's guard),
 *     22 bytes of 13 µs (14 of the 0x04 and 8 of framing), handled loop_us = 100 µs after the last; the 0x03 of
 *     8600, its 29 bytes done at 9017, is handled before (9117). loop_us defaults to 5 ms, an upper bound (lens135.c,
 *     S1): the 0x04 would then be handled only after the next slot 0 and the window would cover almost the whole
 *     frame; 100 µs makes it narrow;
 *   - an edge is counted if its phase is not in [2083, 10526). The first at φ = 1246 of a VD edge, then + 37000 µs,
 *     i.e. + 3668 in phase: φ_i = (1246 + 3668 i) mod 16666. Counted, i = 0, 3, 4, 8, 9, 12, 13, 17, 18, 21, 22, 26,
 *     27, 30, 31, 32, 35, 36, 39, 40, 41, 44, 45, 48, 49, 50, 53, 54, 58, 59, 62, 63, 67, 68, 71, 72, 76, 77, 80:
 *     39 edges. No phase within 123 µs of a bound; two counted edges at most 148 ms apart: a single gesture (pause of
 *     400 ms). */
#define RING_EDGES   81
#define RING_COUNTED 39

static void t_ring_window(void)
{
    long tv;
    uint64_t t0;
    size_t n0, nz = 0, gestures = 0;
    long pulses = 0, frames = 0;
    printf("slow ring, an edge every 37 ms: the board counts the edges of the window 0x04 received -> slot 0, those alone\n");
    bench();
    LP.loop_us = 100;
    l135_init(&L, &LP);
    bsk_journal_init(phy_sim_now);
    bsk_journal_set(true, false);
    mount();
    run_for(4000 * MS);
    CHECK(status().session_state == SESSION_READY && status().ring == RING_APERTURE, "READY, the ring in aperture role (01)");
    n0 = n_vd;
    while (n_vd == n0) run_for(1 * MS);
    tv = (long)n_vd - 1;
    t0 = VD_EDGES[tv] + 16666;                      /* a VD edge, written by hand: 16666 µs after the last one seen */
    jdrain();
    n_jl = 0;
    n0 = n_log;
    for (unsigned i = 0; i < RING_EDGES; i++) {
        run_to(t0 + 1246 + 37000u * i);
        l135_ring_edge(&L, phy_sim_now(), true);
    }
    run_for(1000 * MS);
    jdrain();
    CHECK(VD_EDGES[tv + 1] == t0, "the VD edge of the schedule (%llu)", (unsigned long long)VD_EDGES[tv + 1]);
    for (size_t i = n0; i < n_log && i < LOG_CAP; i++)
        nz += LOG[i].kind == A_RX && LOG[i].frame.msg[0] == 0x05 && LOG[i].frame.len > 61 && LOG[i].frame.msg[61] != 0;
    CHECK(nz == RING_COUNTED, "on the wire: %zu 0x05 carry a non-zero offset 60 (%d expected)", nz, RING_COUNTED);
    for (long k = jfind(0, "* ring ", " gesture "); k >= 0; k = jfind((size_t)k + 1, "* ring ", " gesture ")) {
        const char *p = strstr(JL[k], "pulses="), *f = strstr(JL[k], "frames=");
        gestures++;
        if (p) pulses += strtol(p + 7, NULL, 10);
        if (f) frames += strtol(f + 7, NULL, 10);
    }
    CHECK(gestures == 1 && pulses == RING_COUNTED && frames == RING_COUNTED,
          "the board: one gesture, pulses=%ld frames=%ld (%d expected, %zu line(s))", pulses, frames, RING_COUNTED, gestures);
    bsk_journal_set(false, false);
    CHECK(lens_clean(), "nothing out of model");
}

/* ─────────────────────── the ring according to the switch configuration ─────────────────────── */

/* The aperture setpoint (offsets 3-4) of the last 0x03 sent; 0 without a 0x03. */
static uint16_t last_ap03(void)
{
    for (size_t i = n_log < LOG_CAP ? n_log : LOG_CAP; i-- > 0;)
        if (LOG[i].kind == A_SEND && LOG[i].frame.msg[0] == 0x03) return (uint16_t)(LOG[i].frame.msg[4] | LOG[i].frame.msg[5] << 8);
    return 0;
}

/* Offset 3 of the last 0x04 sent (the body's AF bit: 0x02); 0xEE without a 0x04. */
static uint8_t last_o3_04(void)
{
    for (size_t i = n_log < LOG_CAP ? n_log : LOG_CAP; i-- > 0;)
        if (LOG[i].kind == A_SEND && LOG[i].frame.msg[0] == 0x04) return LOG[i].frame.msg[4];
    return 0xEE;
}

/* The 0x05 received since entry `from` of the journal: how many carry the native aperture (offset 19, bit 0), how
 * many a non-zero offset 60; offset 62 of the last one. */
typedef struct { size_t ap, o60; uint8_t o62; } rx05_t;
static rx05_t rx05(size_t from)
{
    rx05_t r = {0, 0, 0xEE};
    for (size_t i = from; i < n_log && i < LOG_CAP; i++) {
        const bsk_frame_t *f = &LOG[i].frame;
        if (LOG[i].kind != A_RX || f->msg[0] != 0x05 || f->len < 64) continue;
        r.ap += f->msg[20] & 0x01;
        r.o60 += f->msg[61] != 0;
        r.o62 = f->msg[63];
    }
    return r;
}

/* n edges (falling if n < 0), one every 37 ms, then 500 ms of quiet. */
static void ring_slow(int n)
{
    for (int e = 0; e < (n < 0 ? -n : n); e++) {
        run_for(37 * MS);
        l135_ring_edge(&L, phy_sim_now(), n > 0);
    }
    run_for(500 * MS);
}

/* The configuration of the reference lens: 20 in flash (M1 = MF, M2 = APERTURE). The board sends 06 in the 0x08
 * (init.c): the lens applies its flash instead of the forcing (lens135.c, S14). The expected apertures are those of the
 * lens's table (lens135.c, S15), written here by hand: 4543 (11BF) at indices 0-5, 4608 (1200) at indices 6-11,
 * 4693 (1255) at indices 12-17; one index per edge, after a dead zone of 3 edges when the counter starts from 0. */
static void t_ring_custom(void)
{
    size_t from;
    rx05_t r;
    printf("the ring according to the lens's Custom switch (20: M1 = MF, M2 = APERTURE): focus role in MF, native aperture "
           "copied back in APERTURE, a<f> then the ring\n");
    bench();
    L.custom = 0x20;
    mount();
    run_for(4000 * MS);
    from = n_log;
    ring_slow(12);
    r = rx05(from);
    CHECK(status().session_state == SESSION_READY && status().ring == RING_FOCUS && (last_o3_04() & 0x02) == 0 && r.o62 == 0x03,
          "M1 in MF: offset 62 at 03, the board in focus role, the body's AF bit removed (offset 3 of the 0x04 at %02X)", last_o3_04());
    CHECK(r.ap == 0 && r.o60 == 0 && last_ap03() == 0x11BF,
          "twelve edges in MF: no aperture published (%zu), no offset 60 (%zu), the board's setpoint stays 11BF, f/1.8 clamped "
          "to the range (%04X)", r.ap, r.o60, last_ap03());

    L.in.m2 = true;                                 /* the switch in M2 */
    from = n_log;
    run_for(500 * MS);
    r = rx05(from);
    CHECK(status().ring == RING_APERTURE && (last_o3_04() & 0x02) && r.o62 == 0x01,
          "M2 in APERTURE: offset 62 at 01, the board in aperture role, the body's AF bit set (%02X)", last_o3_04());
    /* the starting setpoint, f/1.8 clamped to the range, BF 11, is also the value of index 0: applied or not, the
     * first published value leaves 11BF; the rule (the first published aperture is not taken) is held by
     * t_ring_aperture of test_session_script.c */
    CHECK(r.ap > 0 && last_ap03() == 0x11BF,
          "the lens publishes its aperture (index 0, 11BF, the starting setpoint below the first cell), the board keeps 11BF "
          "(%04X)", last_ap03());
    from = n_log;
    ring_slow(12);
    r = rx05(from);
    CHECK(last_ap03() == 0x1255 && r.o60 == 0,
          "twelve edges towards closed: index 12, the board copies 1255 (%04X); offset 60 never set in APERTURE (%zu)",
          last_ap03(), r.o60);
    ring_slow(-6);
    CHECK(last_ap03() == 0x1200, "six edges towards open: index 6, 1200 (%04X)", last_ap03());
    CHECK(accepted_then(cmd(CMD_APERTURE_SET, 0x1400), ACK_COMPLETED, E_OK, NULL), "a<f>: 1400");
    run_for(1000 * MS);
    CHECK(last_ap03() == 0x1400, "the ring still: a<f> holds, the published aperture has not changed (%04X)", last_ap03());
    ring_slow(6);
    CHECK(last_ap03() == 0x1255,
          "six edges towards closed: the lens restarts from its value, index 12, 1255 — not one third above 1400 (%04X)",
          last_ap03());
    CHECK(lens_clean(), "nothing out of model");
}

/* What the board and the lens show in switch position `m2`: the switch set, 500 ms, then six slow edges towards
 * closed. */
typedef struct { bsk_ring_t ring; rx05_t r; } pos_seen_t;
static pos_seen_t pos_seen(bool m2)
{
    pos_seen_t s;
    size_t from;
    L.in.m2 = m2;
    run_for(500 * MS);
    from = n_log;
    ring_slow(6);
    s.ring = status().ring;
    s.r = rx05(from);
    return s;
}

/* A recovery without cutting the lens, through link loss: the 135 goes silent in READY, the board goes to RECOVERING
 * (without cutting its rails: recovery never cuts them), it speaks again, the board redoes its init up to READY. */
static bool resume_no_cut(void)
{
    uint64_t ts = phy_sim_now(), tr;
    size_t from = n_log;
    L.f.silent = true;
    while (status().session_state != SESSION_RECOVERING && phy_sim_now() < ts + 5000 * MS) run_for(1 * MS);
    tr = entered(SESSION_RECOVERING, ts);
    L.f.silent = false;
    run_for(8000 * MS);
    return tr && entered(SESSION_POWERING, tr) == tr + 3000 * MS && status().session_state == SESSION_READY && L.powered &&
           act_from(from, A_RAIL, ts, 0) < 0 && find(from, A_RX, 0, 0x01) >= 0 && find(from, A_SEND, 2, 0x08) > find(from, A_SEND, 2, 0x01);
}

/* The recovery without a cut: the board resends its 0x01 (FF 01 00, the old body) before its 0x08; the 135, out of
 * the first session's homing with a 0x08 received, forces itself in between (M1 = AF, M2 = MF, in RAM: lens135.c,
 * S14), and the 0x08 with the 0x04 bit that follows does not give it back its flash. Accepted by design: the board
 * does not correct for it. Two ways to get 20 back: CUSTOM WRITE 20 (RAM rewritten at once, which the forcing then
 * leaves alone), or a cut of the lens (flash reloaded). Expected values, written by hand: in 20, M1 = MF (focus
 * role, offset 62 at 03, neither offset 60 nor aperture published), M2 = APERTURE (aperture role, offset 62 at 01,
 * native aperture published, no offset 60); forced, M1 = AF (aperture role, offset 62 at 01, offset 60 set by the
 * ring, no native aperture), M2 = MF (like M1 in 20). */
static void t_ring_custom_resume(void)
{
    pos_seen_t s;
    uint64_t toff, tr, ton;
    uint8_t d[BSK_CUSTOM_DATA];
    uint32_t q;
    printf("resume without cut of the 135 configured 20: M1 in AF, M2 in MF; CUSTOM WRITE 20 or a cut restore 20\n");
    bench();
    L.custom = 0x20;
    mount();
    run_for(4000 * MS);
    CHECK(status().session_state == SESSION_READY, "READY");
    s = pos_seen(false);
    CHECK(s.ring == RING_FOCUS && s.r.o62 == 0x03 && s.r.o60 == 0 && s.r.ap == 0,
          "first session, M1: MF, focus role (ring %d, offset 62 %02X, offset 60 %zu, aperture %zu)", s.ring, s.r.o62, s.r.o60,
          s.r.ap);
    s = pos_seen(true);
    CHECK(s.ring == RING_APERTURE && s.r.o62 == 0x01 && s.r.o60 == 0 && s.r.ap > 0,
          "first session, M2: native aperture (ring %d, offset 62 %02X, offset 60 %zu, aperture %zu)", s.ring, s.r.o62, s.r.o60,
          s.r.ap);

    CHECK(resume_no_cut(), "resume without cut: RECOVERING, POWERING 3 s later, rails held, the 0x01 answered then the 0x08, READY");
    s = pos_seen(false);
    CHECK(s.ring == RING_APERTURE && s.r.o62 == 0x01 && s.r.o60 > 0 && s.r.ap == 0,
          "after the resume, M1 forced to AF: aperture role, offset 60 set (ring %d, offset 62 %02X, offset 60 %zu, aperture %zu)",
          s.ring, s.r.o62, s.r.o60, s.r.ap);
    s = pos_seen(true);
    CHECK(s.ring == RING_FOCUS && s.r.o62 == 0x03 && s.r.o60 == 0 && s.r.ap == 0,
          "after the resume, M2 forced to MF: focus role (ring %d, offset 62 %02X, offset 60 %zu, aperture %zu)", s.ring, s.r.o62,
          s.r.o60, s.r.ap);

    q = cmd(CMD_LENS_CUSTOM, 0x20);
    run_for(1000 * MS);
    CHECK(accepted_then(q, ACK_COMPLETED, E_OK, NULL), "CUSTOM WRITE 20: the lens's reply");
    s = pos_seen(true);
    CHECK(s.ring == RING_APERTURE && s.r.o62 == 0x01 && s.r.o60 == 0 && s.r.ap > 0,
          "CUSTOM WRITE 20, without cut: M2 back in native aperture (ring %d, offset 62 %02X, offset 60 %zu, aperture %zu)",
          s.ring, s.r.o62, s.r.o60, s.r.ap);
    s = pos_seen(false);
    CHECK(s.ring == RING_FOCUS && s.r.o62 == 0x03 && s.r.o60 == 0 && s.r.ap == 0,
          "CUSTOM WRITE 20, without cut: M1 back in MF (ring %d, offset 62 %02X, offset 60 %zu, aperture %zu)", s.ring, s.r.o62,
          s.r.o60, s.r.ap);
    q = cmd(CMD_LENS_CUSTOM, -1);
    run_for(1000 * MS);
    CHECK(accepted_then(q, ACK_COMPLETED, E_OK, NULL), "CUSTOM READ");
    bsk_session_custom_data(d);
    CHECK(d[7] == 0x20, "CUSTOM READ: 20 in flash (%02X)", d[7]);

    CHECK(resume_no_cut(), "again a resume without cut, READY");
    s = pos_seen(false);
    CHECK(s.ring == RING_APERTURE && s.r.o60 > 0 && s.r.ap == 0, "forced again: M1 in AF (ring %d, offset 60 %zu)", s.ring, s.r.o60);
    toff = phy_sim_now();                           /* the lens cut */
    l135_power(&L, toff, false);
    while (status().session_state != SESSION_RECOVERING && phy_sim_now() < toff + 5000 * MS) run_for(1 * MS);
    tr = entered(SESSION_RECOVERING, toff);
    ton = tr + 1000 * MS;
    run_to(ton);
    l135_power(&L, ton, true);
    run_for(15000 * MS);
    CHECK(tr && status().session_state == SESSION_READY, "cut, powered back on: READY");
    s = pos_seen(false);
    CHECK(s.ring == RING_FOCUS && s.r.o62 == 0x03 && s.r.o60 == 0 && s.r.ap == 0,
          "after the cut, M1 in MF: the flash reloaded (ring %d, offset 62 %02X, offset 60 %zu, aperture %zu)", s.ring, s.r.o62,
          s.r.o60, s.r.ap);
    s = pos_seen(true);
    CHECK(s.ring == RING_APERTURE && s.r.o62 == 0x01 && s.r.o60 == 0 && s.r.ap > 0,
          "after the cut, M2 in native aperture (ring %d, offset 62 %02X, offset 60 %zu, aperture %zu)", s.ring, s.r.o62, s.r.o60,
          s.r.ap);
    CHECK(lens_clean() && bsk_bench_refused() == refused0, "nothing outside the model, no refusal from bench_core");
}

/* The AF position (10 from the factory, M1 = AF): the board counts offset 60, two units of the same direction per
 * third on its table (from 11B2, f/1.8: 1200, 1246, 12A5, ...), three thirds per second at most. A fast ring, one
 * edge every 5 ms for 1 s: one unit per frame (offset 60 is a flag), about 60; a third due every two frames, applied
 * at least 22 frames after the previous one (21 frames make 349986 µs, at least 333334 µs between two thirds, and a
 * third is due only on even frames of the gesture): at frames 2, 24 and 46, three thirds, 12A5. */
static void t_ring_af(void)
{
    size_t from;
    long k;
    printf("the ring in AF position (10, factory setting): the board's pulse path — sum, cap, pause\n");
    bench();
    bsk_journal_init(phy_sim_now);
    bsk_journal_set(true, false);
    mount();
    run_for(4000 * MS);
    jdrain();
    from = n_log;
    for (unsigned e = 0; e < 200; e++) {
        run_for(5 * MS);
        l135_ring_edge(&L, phy_sim_now(), true);
    }
    run_for(1000 * MS);
    jdrain();
    k = jfind(0, "* ring ", " gesture ");
    CHECK(status().ring == RING_APERTURE && (last_o3_04() & 0x02) && rx05(from).ap == 0 && rx05(from).o60 > 0,
          "M1 in AF: aperture role, offset 60 set, no native aperture");
    CHECK(last_ap03() == 0x12A5, "one second of fast ring: three thirds, 12A5 (%04X)", last_ap03());
    CHECK(k >= 0 && strstr(JL[k], " thirds=3 ") && !strstr(JL[k], " capped=0") && jfind((size_t)k + 1, "* ring ", " gesture ") < 0,
          "one gesture line, closed by the pause: three thirds, the others lost ('%s')", k >= 0 ? JL[k] : "");
    bsk_journal_set(false, false);
    CHECK(lens_clean(), "nothing out of model");
}

/* ─────────────────────────── LOG ALL at 60 Hz ─────────────────────────── */

/* One minute of LOG ALL from power-on: the init (its 0x0A included), two gotos, the ring turning, drained every 20 ms
 * like the board's task. Each decoded frame of the journal is compared, byte for byte, with the next one in its
 * direction on the wire (the records of __wrap_bsk_phy_send and __wrap_bsk_phy_poll): same instant to the
 * millisecond, same class, number, length, message. */
#define MINUTE_US  (60000u * MS)
#define DRAIN_US   (20u * MS)       /* the board's journal task: 20 ms when the ring is empty */
#define WRITE_US   (500u * MS)      /* the journal task: a line waits for USB 500 ms at most */
/* The ESP32-C3's USB Serial/JTAG link: USB 2.0 full speed (12 Mbit/s), CDC-ACM, 64-byte bulk packets (ESP32-C3
 * technical reference manual, chapter "USB Serial/JTAG Controller").
 * The floor retained: one 64-byte packet per 1 ms USB frame, 64 000 bytes per second — the link's throughput if the
 * host reads it only once per USB frame; in bulk, the standard allows up to 19 per frame (USB 2.0, § 5.8.4). */
#define USB_FLOOR_BPS 64000u

typedef struct {
    size_t   wi[2];                 /* the next wire record to compare, per direction (0: sent, 1: received) */
    unsigned same, differ, diff_lines, x1d, ack06, o60, x0a;
} wire_cmp_t;

static void minute_frame(const jd_frame_t *d, void *ctx)
{
    wire_cmp_t *c = ctx;
    act_kind_t k = d->rx ? A_RX : A_SEND;
    size_t *i = &c->wi[d->rx];
    const bsk_frame_t *w;
    while (*i < n_log && *i < LOG_CAP && LOG[*i].kind != k) (*i)++;
    if (*i >= n_log || *i >= LOG_CAP) {
        if (!c->differ++) printf("    %s frame 0x%02X in the log at %llu ms: none on the wire\n", d->rx ? "received" : "sent",
                                 d->f.msg[0], (unsigned long long)d->ms);
        return;
    }
    w = &LOG[*i].frame;
    if (!d->known || d->ms != LOG[*i].t / 1000 || d->f.cls != w->cls || d->f.seq != w->seq || d->f.len != w->len ||
        memcmp(d->f.msg, w->msg, w->len)) {
        if (!c->differ++)
            printf("    %s frame 0x%02X in the log at %llu ms (%s): not the one on the wire (0x%02X at %llu µs)\n", d->rx ? "received" : "sent",
                   d->f.msg[0], (unsigned long long)d->ms, d->diff ? "diff" : "whole", w->msg[0],
                   (unsigned long long)LOG[*i].t);
    } else {
        c->same++;
        c->diff_lines += d->diff;
        c->x1d += !d->rx && w->msg[0] == 0x04 && w->len > 14 && w->msg[14] == 0x1D;
        c->ack06 += d->rx && w->msg[0] == 0x06 && w->len > 40;
        c->o60 += d->diff && d->rx && w->msg[0] == 0x05 && w->len > 61 && w->msg[61] != 0;
        c->x0a += w->msg[0] == 0x0A;
    }
    (*i)++;
}

/* The minute of LOG ALL described above: every frame of the wire in the journal and rebuilt from it, nothing lost
 * or muted; the worst second below half the USB floor; the 8 KB ring holding between two drains and through 500 ms of
 * blocked USB; the pair at its phase throughout. LOG ALL shows the whole bus without changing what the board does
 * on it. */
static void t_log_all_minute(void)
{
    static jd_meter_t m;
    wire_cmp_t c = {{0, 0}, 0, 0, 0, 0, 0, 0, 0};
    uint64_t t0, edge = 0;
    uint32_t d0, worst_s, worst_w;
    size_t wire = 0, pairs = 0, off_phase = 0;
    bool up = true;
    printf("LOG ALL, one minute at 60 Hz: every frame in the log and rebuilt, nothing lost, the throughput\n");
    bench();
    bsk_journal_init(phy_sim_now);
    jd_reset();
    memset(&m, 0, sizeof m);
    d0 = bsk_journal_dropped();
    bsk_journal_set(true, true);
    t0 = m.t0_us = phy_sim_now();
    mount();
    for (uint64_t t = t0 + DRAIN_US; t <= t0 + MINUTE_US; t += DRAIN_US) {
        uint64_t el = t - t0;
        if (el == 6000 * MS) (void)cmd(CMD_FOCUS_GOTO, 20000);
        if (el == 12000 * MS) (void)cmd(CMD_FOCUS_GOTO, 15000);
        if (el == 20000 * MS) edge = t;                      /* the ring: an edge every 37 ms, 10 s, then reversed */
        while (edge && edge <= t && edge < t0 + 40000 * MS) {
            run_to(edge);
            if (edge >= t0 + 30000 * MS) up = false;
            l135_ring_edge(&L, phy_sim_now(), up);
            edge += 37 * MS;
        }
        if (el == 45000 * MS) (void)cmd(CMD_FOCUS_GOTO, 25000);
        run_to(t);
        jd_drain(&m, t, minute_frame, &c);
    }
    for (size_t i = 0; i < n_log && i < LOG_CAP; i++) wire += LOG[i].kind == A_SEND || LOG[i].kind == A_RX;
    for (size_t v = 0; v + 1 < n_vd; v++) {                  /* the pair at its phase, LOG ALL kept up */
        long i03 = -1;
        if (VD_EDGES[v] < t0 + 5000 * MS) continue;           /* the loop started */
        for (size_t i = 0; i < n_log && i < LOG_CAP; i++)
            if (LOG[i].kind == A_SEND && LOG[i].frame.msg[0] == 0x03 && LOG[i].t >= VD_EDGES[v] && LOG[i].t < VD_EDGES[v + 1]) {
                i03 = (long)i;
                break;
            }
        pairs++;
        off_phase += i03 < 0 || LOG[i03].t != VD_EDGES[v] + PAIR03 || count_sent(VD_EDGES[v], VD_EDGES[v + 1], 0x03) != 1 ||
                     count_sent(VD_EDGES[v], VD_EDGES[v + 1], 0x04) != 1 ||
                     find((size_t)i03, A_SEND, 1, 0x04) < 0 || LOG[find((size_t)i03, A_SEND, 1, 0x04)].t != VD_EDGES[v] + PAIR04;
    }
    worst_s = jd_worst_second(&m, 60);
    worst_w = jd_worst_window(&m, WRITE_US / DRAIN_US);
    printf("    %u frames in the log (%zu on the wire), %u as diffs, %llu lines; %llu bytes/s on average, %lu at worst over "
           "one second; the ring buffer: %zu bytes at most at one flush (20 ms), %lu at most in 500 ms\n",
           m.frames, wire, c.diff_lines, (unsigned long long)m.lines, (unsigned long long)(m.bytes / 60), (unsigned long)worst_s,
           m.ring_max, (unsigned long)worst_w);
    CHECK(status().session_state == SESSION_READY && status().focus_position == 25000, "READY, the last goto arrived (%d)",
          (int)status().focus_position);
    CHECK(c.same == wire && c.differ == 0 && m.unknown == 0 && m.bad == 0,
          "every wire frame in the log, in the order of its direction, rebuilt byte for byte (%u of %zu)", c.same, wire);
    CHECK(bsk_journal_dropped() == d0 && m.lost == 0 && m.rxflood == 0, "nothing muted or lost: dropped %lu, lost %u, rxflood %u",
          (unsigned long)(bsk_journal_dropped() - d0), m.lost, m.rxflood);
    CHECK(c.x0a >= 2 && c.x1d >= 3 && c.ack06 >= 3 && c.o60 > 0 && c.diff_lines * 10 > wire * 9,
          "the flow covered: the 0x0A and its reply (%u), the 0x04 + 0x1D (%u), the 0x06 acked (%u), the offset 60 of the "
          "0x05 non-zero as a diff (%u), nine frames in ten as diffs",
          c.x0a, c.x1d, c.ack06, c.o60);
    CHECK(worst_s * 2 < USB_FLOOR_BPS, "the worst second (%lu bytes) below half the USB link floor (%u bytes/s)",
          (unsigned long)worst_s, USB_FLOOR_BPS);
    CHECK(m.ring_max < 8192 && worst_w < 8192, "the 8 KB ring buffer holds between two flushes (%zu), and 500 ms of blocked USB (%lu)",
          m.ring_max, (unsigned long)worst_w);
    CHECK(pairs >= 3000 && off_phase == 0, "the pair at VD + 8.6 / + 10.1 ms under LOG ALL: %zu edges, %zu off phase", pairs,
          off_phase);
    CHECK(lens_clean(), "nothing out of model");
    bsk_journal_set(false, false);
}

/* ─────────────────────────── recording a bus scenario (CAPTURE) ─────────────────────────── */

/* One bus scenario played three times (PROTOCOL.md § 3, CAPTURE): recording started without a lens, then the 135
 * mounted (its init and its 0x0A), a goto at 4.5 s, the ring turned from 6 to 8 s in one direction then the other,
 * 9 s in all. Pass A: LOG ALL and recording; pass B: recording only, LOG off; pass C: neither. A's recording is A's
 * LOG ALL journal, line for line (except for the chunk number, which is its own); those of A and B have their
 * decoded frames equal to those on their pass's wire, all of them, in the order of their direction, the full init of
 * the 135 mounted after their start, and the same event lines; the frames sent to the lens are the same in all
 * three passes; with LOG off, nothing enters the ring. */
#define SCEN_US (9000u * MS)
static char CAP_A[262144], CAP_B[262144], LIVE_A[262144];
static size_t n_live_a;
typedef struct {
    uint64_t    t;
    bsk_frame_t f;
} sent_t;
static sent_t EMIT[3][4096];
static size_t n_emit[3];

/* The ring drained: its lines appended to `dst` (NULL: only counted), each followed by '\n'. */
static size_t ring_drain(char *dst, size_t *n, size_t cap)
{
    char b[400];
    uint32_t g;
    size_t k, lines = 0;
    while ((k = bsk_journal_take(b, sizeof b - 1, &g)) > 0) {
        lines++;
        if (dst && *n + k + 1 <= cap) {
            memcpy(dst + *n, b, k);
            dst[*n + k] = '\n';
            *n += k + 1;
        }
    }
    return lines;
}

/* One pass: returns the lines the ring received. */
static size_t capture_pass(int k, bool log_all, char *cap, size_t size)
{
    uint64_t t0, edge = 0;
    size_t ring = 0;
    bool up = true;
    bench();
    bsk_journal_init(phy_sim_now);
    bsk_journal_set(log_all, log_all);
    ring_drain(NULL, NULL, 0);
    if (cap) {
        bsk_journal_capture_init(cap, size);
        bsk_journal_capture_start();
    }
    t0 = phy_sim_now();
    mount();
    for (uint64_t t = t0 + DRAIN_US; t <= t0 + SCEN_US; t += DRAIN_US) {
        if (t - t0 == 4500 * MS) (void)cmd(CMD_FOCUS_GOTO, 20000);
        if (t - t0 == 6000 * MS) edge = t;
        while (edge && edge <= t && edge < t0 + 8000 * MS) {
            run_to(edge);
            if (edge >= t0 + 7000 * MS) up = false;
            l135_ring_edge(&L, phy_sim_now(), up);
            edge += 37 * MS;
        }
        run_to(t);
        ring += ring_drain(log_all ? LIVE_A : NULL, &n_live_a, sizeof LIVE_A);
    }
    bsk_journal_capture_stop();
    bsk_journal_set(false, false);
    n_emit[k] = 0;
    for (size_t i = 0; i < n_log && i < LOG_CAP; i++)
        if (LOG[i].kind == A_SEND && n_emit[k] < sizeof EMIT[k] / sizeof EMIT[k][0])
            EMIT[k][n_emit[k]++] = (sent_t){LOG[i].t, LOG[i].frame};
    return ring;
}

/* The lines of `b` (`n` bytes) without their chunk number ("#<id>" reduced to "#"): the number belongs to each
 * reader. */
static size_t no_ids(const char *b, size_t n, char *o)
{
    size_t w = 0;
    for (size_t i = 0; i < n; i++) {
        o[w++] = b[i];
        if (b[i] == '#')
            while (i + 1 < n && b[i + 1] >= '0' && b[i + 1] <= '9') i++;
    }
    return w;
}

/* The transmissions of two passes: the same frames at the same instants. The board's sequence number (0 to 0xEF,
 * components/txn/txn.c) is not reset by bench(): it is compared counted from the first frame of its pass. */
static bool same_sent(int a, int b)
{
    if (n_emit[a] != n_emit[b] || !n_emit[a]) return false;
    for (size_t i = 0; i < n_emit[a]; i++) {
        const sent_t *x = &EMIT[a][i], *y = &EMIT[b][i];
        if (x->t != y->t || x->f.cls != y->f.cls || (x->f.seq + 240 - EMIT[a][0].f.seq) % 240 != (y->f.seq + 240 - EMIT[b][0].f.seq) % 240 ||
            x->f.len != y->f.len || memcmp(x->f.msg, y->f.msg, x->f.len))
            return false;
    }
    return true;
}

/* A recording of the pass just finished, read line by line: its decoded frames against that pass's wire (all of
 * them, in the order of their direction, byte for byte), the init requests in order, and the scenario's landmark
 * lines in order; its lines other than frames copied into `ev` (joined by '\n'). Returns its lines. */
static size_t capture_read(const char *cap, size_t bytes, const char *name, char *ev, size_t *n_ev)
{
    static const uint8_t INIT[] = {0x01, 0x07, 0x3F, 0x08, 0x0B, 0x09, 0x0D, 0x10, 0x0A};   /* § 7: 0x3F after 0x07 */
    static const struct { const char *pre, *in; } MARKS[] = {
        {"* xdetect ", " present"}, {"* session ", " powering"}, {"* std ", " step=handshake result=ok"},
        {"* std ", " step=08 body_flags=06 samyang=yes"}, {"* session ", " ready"}, {"* motion ", " arrived"},
        {"* ring ", " gesture pulses="}};
    wire_cmp_t c = {{0, 0}, 0, 0, 0, 0, 0, 0, 0};
    size_t wire = 0, n_init = 0, n_marks = 0, lines = 0;
    unsigned bad = 0, unknown = 0;
    *n_ev = 0;
    jd_reset();
    for (size_t i = 0, b = 0; i < bytes; i++) {
        char l[400];
        jd_frame_t d;
        const char *why;
        jd_rc_t rc;
        if (cap[i] != '\n') continue;
        snprintf(l, sizeof l, "%.*s", (int)(i - b), cap + b);
        b = i + 1;
        lines++;
        if (n_marks < sizeof MARKS / sizeof MARKS[0] && !strncmp(l, MARKS[n_marks].pre, strlen(MARKS[n_marks].pre)) &&
            strstr(l, MARKS[n_marks].in))
            n_marks++;
        rc = jd_line(l, &d, &why);
        bad += rc == JD_BAD;
        if (strncmp(l, "* rx ", 5) && strncmp(l, "* tx ", 5)) {
            memcpy(ev + *n_ev, l, strlen(l));
            *n_ev += strlen(l);
            ev[(*n_ev)++] = '\n';
        }
        if (rc != JD_FRAME) continue;
        unknown += !d.known;
        if (!d.rx && d.f.cls == 2 && n_init < sizeof INIT && d.f.msg[0] == INIT[n_init]) n_init++;
        minute_frame(&d, &c);
    }
    for (size_t i = 0; i < n_log && i < LOG_CAP; i++) wire += LOG[i].kind == A_SEND || LOG[i].kind == A_RX;
    CHECK(c.same == wire && c.differ == 0 && bad == 0 && unknown == 0 && c.x0a >= 2 && c.x1d >= 1 && c.o60 > 0,
          "%s: every wire frame recorded, rebuilt byte for byte (%u of %zu), the 0x0A, the goto, the ring", name,
          c.same, wire);
    CHECK(n_init == sizeof INIT, "%s: the init requests, from the 0x01 to the 0x0A, in order (%zu)", name, n_init);
    CHECK(n_marks == sizeof MARKS / sizeof MARKS[0], "%s: the presence, the start-up, the handshake, the 0x08, READY, "
          "the goto arrived, the ring gesture, in order (%zu)", name, n_marks);
    return lines;
}

/* The three passes of the CAPTURE scenario described above: the recording is the LOG ALL journal, with LOG off as
 * well as on; every frame of the wire and the whole init rebuilt from it; the frames sent to the lens the same,
 * recording or not. */
static void t_capture_bus(void)
{
    static char na[262144], nl[262144], ev_a[65536], ev_b[65536];
    bsk_journal_capture_t ca, cb;
    size_t ring_b, ring_c, la, ll, n_ev_a, n_ev_b;
    uint32_t d0;
    printf("CAPTURE against the fake 135: the recording is the log of LOG ALL, without LOG as with it, the complete init "
           "of the 135 mounted after its start; what is sent unchanged\n");
    n_live_a = 0;
    d0 = bsk_journal_dropped();
    (void)capture_pass(0, true, CAP_A, sizeof CAP_A);
    bsk_journal_capture(&ca);
    CHECK(ca.have && !ca.run && !ca.full && ca.lines > 1000 && ca.bytes < sizeof CAP_A,
          "A: %lu lines, %lu bytes, not full", (unsigned long)ca.lines, (unsigned long)ca.bytes);
    CHECK(bsk_journal_dropped() == d0, "A: LOG ALL lost or muted nothing (%lu)", (unsigned long)(bsk_journal_dropped() - d0));
    la = no_ids(CAP_A, ca.bytes, na);
    ll = no_ids(LIVE_A, n_live_a, nl);
    CHECK(la == ll && !memcmp(na, nl, la), "A: the recording is the log of LOG ALL, line for line (%zu, %zu bytes)",
          la, ll);
    CHECK(capture_read(CAP_A, ca.bytes, "A", ev_a, &n_ev_a) == ca.lines, "A: each line ended by its line ending");

    ring_b = capture_pass(1, false, CAP_B, sizeof CAP_B);
    bsk_journal_capture(&cb);
    CHECK(capture_read(CAP_B, cb.bytes, "B", ev_b, &n_ev_b) == cb.lines && cb.lines == ca.lines,
          "B, LOG off: as many lines as A (%lu)", (unsigned long)cb.lines);
    CHECK(n_ev_a == n_ev_b && !memcmp(ev_a, ev_b, n_ev_a), "B: the same event lines as A (%zu bytes)", n_ev_b);
    ring_c = capture_pass(2, false, NULL, 0);
    CHECK(ring_b == 0 && ring_c == 0, "LOG off: nothing in the ring buffer, recording or not (%zu, %zu)", ring_b, ring_c);
    CHECK(n_emit[0] > 900 && same_sent(0, 2) && same_sent(1, 2),
          "the frames sent to the lens: the same, at the same instants, recording active or not (%zu, %zu, %zu)",
          n_emit[0], n_emit[1], n_emit[2]);
    CHECK(lens_clean(), "nothing out of model");
}

/* The bytes a reception error discarded reach the journal through SESSION, with the expected lines written by hand
 * (the injections described above R07); the session stays in OFF and sends nothing. */
static void t_journal_rejected(void)
{
    static uint8_t b[4100];
    size_t n, sent = 0;
    printf("log: the bytes a reception error discarded, from the simulated PHY to the log by SESSION\n");
    bench();
    phy_sim_mounted();                              /* without it, the XDETECT interlock refuses the lines */
    CHECK(__real_bsk_phy_lines(true), "the lines driven by the test, the session in OFF: the reception open");
    bsk_journal_init(phy_sim_now);
    bsk_journal_set(true, false);
    jdrain();

    n = fr_hex(R07, b, 64);
    memcpy(b + n, (const uint8_t[]){0x01, 0x02, 0x03, 0x04, 0x05}, 5);
    phy_sim_lens_raw(b, n + 5);                     /* at 1000 ms; the last byte at 1000.624 ms */
    run_for(100 * MS);
    jdrain();
    CHECK(n_jl == 2 && !strcmp(JL[0], "* rx 1000 F0 2B 00 02 00 07 01 03 70 01 00 01 05 00 00 08 00 00 00 00 00 60 92 86 5E 00 00 00 "
                                      "00 00 00 00 00 00 00 00 00 00 00 00 8D 02 55"),
          "LOG ON: the valid frame first ('%.40s')", n_jl ? JL[0] : "");
    CHECK(n_jl == 2 && !strcmp(JL[1], "* rx 1020 err=framing n=5 01 02 03 04 05"),
          "then the 5 discarded bytes, 20 ms after the last, without cs_us ('%s')", n_jl > 1 ? JL[1] : "");

    n = fr_hex(SONY01, b, 64);
    phy_sim_lens_raw(b, n - 1);                     /* at 1100 ms, 40 bytes, the last at 1100.52 ms */
    run_for(100 * MS);
    jdrain();
    CHECK(n_jl == 1 && !strcmp(JL[0], "* rx 1120 err=framing n=40 F0 29 00 02 00 01 FF 9F FF 5D EE 60 18 DE FF 0F F8 01 "
                                      "00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 71 07"),
          "the Sony 0x01 without its 55: a stale frame start, discarded 20 ms later, its 40 bytes ('%s')",
          n_jl ? JL[0] : "");

    for (size_t k = 0; k < 300; k++) b[k] = (uint8_t)k;
    memcpy(b, (const uint8_t[]){0xF0, 0x2C, 0x01, 0x02, 0x00}, 5);
    phy_sim_lens_raw(b, 300);                       /* at 1200 ms, the last byte at 1203.9 ms */
    run_for(100 * MS);
    jdrain();
    CHECK(n_jl == 4 && chunks_are("* rx 1223 err=framing n=300 omitted=44", b),
          "a 300-byte frame: the first 256 in four chunks, 44 omitted, 20 ms later (%zu line(s))", n_jl);

    for (size_t k = 0; k < sizeof b; k++) b[k] = (uint8_t)(k * 7);
    phy_sim_lens_raw(b, sizeof b);                  /* at 1300 ms, 4096 bytes discarded at byte 4096: 1353.248 ms */
    run_for(100 * MS);
    jdrain();
    CHECK(n_jl == 5 && chunks_are("* rx 1353 err=framing n=4096 omitted=3840", b),
          "4096 bytes discarded: the first 256 of its 4096 bytes in four chunks, 3840 omitted (%zu line(s))", n_jl);
    CHECK(n_jl == 5 && !strcmp(JL[4], "* rx 1373 err=framing n=4 00 07 0E 15"),
          "then its last 4 bytes, 20 ms later ('%s')", n_jl == 5 ? JL[4] : "");

    for (size_t k = 0; k < n_log && k < LOG_CAP; k++) sent += LOG[k].kind == A_SEND;
    CHECK(status().session_state == SESSION_OFF && sent == 0, "the session stays in OFF, nothing is sent (%zu)", sent);
    bsk_journal_set(false, false);
}

/* The Sony FE 24-105 G answers the 0x01 and lowers LENS_CS as soon as its last byte is out; the board's UART delivers
 * the final 55 after the drop (phy_sim_lens_raw_late). The fake 135 powered off answers nothing: the handshake runs to
 * its deadline, the 0x01 goes out, and the Sony's response is injected 6 ms later, as in the bench capture
 * 7_Docs/E-Mount/traces/emount-bench-2026-09-28T17-45-01-034Z.txt (lines 16-17, 6955 -> 6961). The 0x01 must count as
 * answered: the 0x07 follows, not a second 0x01. */
static void t_sony_late_55(void)
{
    uint8_t b[64];
    size_t n = fr_hex(SONY01, b, sizeof b);
    long i01, irx, i07;
    printf("the Sony: the 55 of its reply to the 0x01 after LENS_CS drops, the whole frame, the 0x01 answered\n");
    bench();
    d2(true);
    for (i01 = -1; i01 < 0 && phy_sim_now() < T0 + 2000 * MS; i01 = find(0, A_SEND, 2, 0x01)) run_for(1 * MS);
    CHECK(i01 >= 0, "control: the 0x01 goes out");
    if (i01 < 0) return;
    run_to(LOG[i01].t + 6 * MS);
    phy_sim_lens_raw_late(b, n, 1);
    run_for(50 * MS);
    irx = find((size_t)i01, A_RX, 0, 0x01);
    CHECK(irx >= 0 && LOG[irx].frame.len == 33 && LOG[irx].frame.msg[32] == 0x00 && LOG[irx].t == LOG[i01].t + 6 * MS + 41 * 13,
          "the reply comes up whole, at its 55, received after LENS_CS drops");
    i07 = find((size_t)i01, A_SEND, 2, 0x07);
    CHECK(irx >= 0 && i07 > irx && LOG[i07].t == LOG[irx].t && count_sent(0, phy_sim_now(), 0x01) == 1,
          "the 0x01 counts as answered: the 0x07 goes out on its reply, no second 0x01");
}

/* ─────────────────────────── RESTORING ─────────────────────────── */

/* The fake 135's mark key (computed by hand); the stored value: the position (bits 0-15) and the direction (bits
 * 16-23: 1 increasing, 2 decreasing, 0 unknown). The fake 135 ends its init at 16384 (the end-of-homing rest
 * position, POS_REST), its limits 13878 / 30733; it is the 135 (LensType2 8): X = 200. */
#define KEY135 "01030800bf087"
#define INC (1u << 16)
#define DEC (2u << 16)

/* The targets of the 0x1D sent since entry `from` of the journal, in order (1D lo hi 00 00); their count. */
static size_t targets_1d(size_t from, uint16_t *t, size_t cap)
{
    size_t n = 0;
    for (size_t i = from; i < n_log && i < LOG_CAP; i++)
        if (LOG[i].kind == A_SEND && LOG[i].frame.msg[0] == 0x04 && LOG[i].frame.len == 19 && LOG[i].frame.msg[14] == 0x1D) {
            if (n < cap) t[n] = (uint16_t)(LOG[i].frame.msg[15] | LOG[i].frame.msg[16] << 8);
            n++;
        }
    return n;
}

/* The store preloaded (`v` under KEY135), then the cold start of the fake 135; `ms` of virtual time. */
static void restore_boot(uint32_t v, uint64_t ms)
{
    bench();
    store_sim_poke(KEY135, v);
    mount();
    run_for(ms * MS);
}

/* The first index of chg[] after `from` that carries `state`, n_chg otherwise. */
static size_t chg_at(size_t from, uint8_t state)
{
    while (from < n_chg && chg[from].state != state) from++;
    return from;
}

/* ─────────────────────────── reception outside driven lines ─────────────────────────── */

/* The DEBUG counters (PROTOCOL.md § 3): the journal's lost lines, the frames refused by bench_core, and those that
 * SESSION reports (bsk_session_debug). */
typedef struct { uint32_t dropped, refused; bsk_session_debug_t d; } dbg_t;

static dbg_t dbg(void)
{
    dbg_t r = {bsk_journal_dropped(), bsk_bench_refused(), {0}};
    bsk_session_debug(&r.d);
    return r;
}

static bool dbg_same(dbg_t a, dbg_t b)
{
    return a.dropped == b.dropped && a.refused == b.refused && a.d.evq_drop == b.d.evq_drop && a.d.ev_back == b.d.ev_back &&
           a.d.ev_back_us == b.d.ev_back_us && a.d.tx_wait_us == b.d.tx_wait_us && a.d.tx_timeout == b.d.tx_timeout &&
           a.d.pair_late == b.d.pair_late && a.d.pair_late_us == b.d.pair_late_us && a.d.fault_motor == b.d.fault_motor &&
           a.d.fault_logic == b.d.fault_logic;
}

/* What arrives on RXD from a lens whose lines are not driven (the first trace of the v1.0 board: after each p0, a
 * burst of `* rx <t> err=bus` and random bytes), injected at the current instant under LOG ON: a valid frame (R07),
 * bytes of that trace followed by a frame start with nothing after it, three UART driver errors; then 60 ms, the
 * frame start stale 20 ms after its last byte. The lines stay at rest, and nothing from reception reaches SESSION:
 * no event, no `* rx` line in the journal, no state change, no DEBUG counter that moves. */
static void deaf(const char *when)
{
    static const uint8_t junk[] = {0xBF, 0xFF, 0xD0, 0xBF, 0xFF, 0x3C, 0x7B, 0xA5, 0xF0, 0x2B, 0x00};
    uint8_t b[64];
    size_t n = fr_hex(R07, b, sizeof b), rx0 = n_rx_ev, chg0 = n_chg, mchg0 = n_mchg;
    bool rest = rest_all();
    dbg_t d0;
    long i;
    bsk_journal_set(true, false);
    jdrain();
    d0 = dbg();
    phy_sim_lens_raw(b, n);
    phy_sim_lens_raw(junk, sizeof junk);
    for (int k = 0; k < 3; k++) phy_sim_bus_error();
    run_for(60 * MS);
    jdrain();
    i = jfind(0, "* rx ", NULL);
    CHECK(rest && rest_all(), "%s: the lines at rest", when);
    CHECK(n_rx_ev == rx0, "%s: no reception event reported to the SESSION (%zu)", when, n_rx_ev - rx0);
    CHECK(i < 0, "%s: no * rx line in the log ('%s')", when, i >= 0 ? JL[i] : "");
    CHECK(n_chg == chg0 && n_mchg == mchg0, "%s: no state change, neither SESSION nor MOTION", when);
    CHECK(dbg_same(dbg(), d0), "%s: no DEBUG counter moves", when);
}

/* Then the lines driven by the session itself: reception reopened, the init read, READY. */
static void hears(const char *when)
{
    size_t rx0 = n_rx_ev;
    run_for(4000 * MS);
    jdrain();
    CHECK(status().session_state == SESSION_READY && n_rx_ev > rx0 && jfind(0, "* rx ", NULL) >= 0,
          "%s: the reception reopened with the lines, the init read, READY", when);
    bsk_journal_set(false, false);
}

/* Reception is open only with the lines driven (bsk_phy.h, bsk_phy_lines): in OFF after p0, in OFF after the lens is
 * removed, and while the rails are being established, nothing arriving on RXD reaches SESSION. */
static void t_rx_window(void)
{
    printf("reception closed outside driven lines: OFF after p0, OFF after a removal, rails coming up\n");
    ready();
    bsk_journal_init(phy_sim_now);
    CHECK(accepted_then(cmd(CMD_DETACH, 0), ACK_COMPLETED, E_OK, NULL) && status().session_state == SESSION_OFF, "p0: OFF");
    deaf("OFF after p0");
    CHECK(accepted_then(cmd(CMD_ATTACH, 0), ACK_COMPLETED, E_OK, NULL), "p1");
    hears("p1");

    ready();
    bsk_journal_init(phy_sim_now);
    d2(false);
    run_for(400 * MS);
    CHECK(status().session_state == SESSION_OFF, "the lens removed, D2 dropped: OFF");
    deaf("OFF after a removal");
    d2(true);
    hears("the lens mounted again");

    bench();
    bsk_journal_init(phy_sim_now);
    mount();
    while (status().session_state != SESSION_POWERING && phy_sim_now() < T0 + 1000 * MS) run_for(1 * MS);
    CHECK(status().session_state == SESSION_POWERING && phy_sim_wires()->rail[BSK_RAIL_LOGIC],
          "POWERING, the logic rail on, the lines not yet driven");
    deaf("the rails coming up");
    hears("the rails up");
}

/* Each trip, its targets computed by hand from 16384, X = 200, limits 13878 / 30733. The fake 135 decides the end of
 * its startup on a single 0x06 read: the last direction is unknown, and on the mark the backlash is taken up by the
 * overshoot (the last known direction: t_restore_equal of test_session_script.c). */
static void t_restore_paths(void)
{
    static const struct {
        uint32_t v;
        const char *what;
        uint16_t t[2];
        size_t n;
    } C[] = {
        {20000 | INC, "20000, increasing, from 16384: on the right side, straight to the mark", {20000}, 1},
        {20000, "20000, unknown direction: decreasing, from 16384 the wrong side: 20200 then 20000", {20200, 20000}, 2},
        {14400 | INC, "14400, increasing, from 16384 the wrong side: 14200 then 14400", {14200, 14400}, 2},
        {14400 | DEC, "14400, decreasing, from 16384: on the right side, straight to the mark", {14400}, 1},
        {13950 | INC, "13950, increasing: 13750 below the low limit, clamped to 13878, then 13950", {13878, 13950}, 2},
        {30650, "30650, unknown direction: 30850 beyond the high limit, clamped to 30733, then 30650", {30733, 30650}, 2},
        {16384 | INC, "16384, increasing, on the mark, the last direction unknown: 16184 then 16384", {16184, 16384}, 2},
        {16384, "16384, unknown direction, on the mark, the last direction unknown: 16584 then 16384", {16584, 16384}, 2},
        {20000 | 5u << 16, "20000, invalid direction (5): like unknown, decreasing: 20200 then 20000",
         {20200, 20000}, 2},
        {14400 | 3u << 16, "14400, invalid direction (3): decreasing, on the right side, straight to the mark", {14400}, 1},
    };
    printf("RESTORING, fake 135: each path, direct or with a 200-step overshoot, clamped; READY on the mark\n");
    for (size_t k = 0; k < sizeof C / sizeof C[0]; k++) {
        uint16_t t[4] = {0};
        size_t n, ir, iy;
        bsk_status_t st;
        restore_boot(C[k].v, 12000);
        st = status();
        n = targets_1d(0, t, 4);
        ir = chg_at(0, SESSION_RESTORING);
        iy = chg_at(ir, SESSION_READY);
        CHECK(ir < n_chg && ir > 0 && chg[ir - 1].state == SESSION_IDENTIFYING && iy == ir + 1 && iy + 1 == n_chg,
              "%s: IDENTIFYING, RESTORING, READY", C[k].what);
        CHECK(n == C[k].n && t[0] == C[k].t[0] && (n < 2 || t[1] == C[k].t[1]), "%s: %zu 0x1D, %u %u", C[k].what, n, t[0], t[1]);
        CHECK(st.session_state == SESSION_READY && st.motion_state == MOTION_ARRIVED && st.position_valid &&
                  st.focus_position == (int32_t)(C[k].v & 0xFFFF) && l135_position(&L) == (int32_t)(C[k].v & 0xFFFF),
              "%s: READY, ARRIVED at %ld", C[k].what, (long)st.focus_position);
        CHECK(n_acks == 0 && g_store_sim.writes == 0 && st.mark_valid && st.mark_position == (int32_t)(C[k].v & 0xFFFF),
              "%s: no ack, nothing written to the store (the mark is written only on a gesture), the mark intact", C[k].what);
        CHECK(!any_40() && lens_clean() && bsk_bench_refused() == refused0, "%s: no 0x40, no refusal, nothing outside the model", C[k].what);
    }
}

/* Without a mark, or with a mark outside the 0x06's limits (13000 < 13878, 31000 > 30733, stored without direction):
 * READY without RESTORING, without 0x1D. */
static void t_restore_none(void)
{
    printf("RESTORING, fake 135: without a mark, or a mark outside the limits: READY without motion\n");
    bench();
    mount();
    run_for(6000 * MS);
    CHECK(status().session_state == SESSION_READY && entered(SESSION_RESTORING, 0) == 0 && count_1d(0, NULL) == 0 &&
              status().focus_position == 16384,
          "without a mark: READY at 16384, neither RESTORING nor 0x1D");
    restore_boot(13000, 6000);
    CHECK(status().session_state == SESSION_READY && entered(SESSION_RESTORING, 0) == 0 && count_1d(0, NULL) == 0 &&
              status().focus_position == 16384 && status().mark_position == 13000,
          "13000, outside the limits: READY at 16384, neither RESTORING nor 0x1D; the mark published as is");
    restore_boot(31000, 6000);
    CHECK(status().session_state == SESSION_READY && entered(SESSION_RESTORING, 0) == 0 && count_1d(0, NULL) == 0 &&
              status().focus_position == 16384 && status().mark_position == 31000,
          "31000, beyond the high limit (30733): READY at 16384, neither RESTORING nor 0x1D");
}

/* q during the return to mark: the 0x1C at once, READY, position valid; no more 0x1D. */
static void t_restore_stop(void)
{
    size_t from;
    uint32_t q;
    uint64_t ts;
    long a;
    printf("RESTORING, fake 135: q stops the return to the mark, 0x1C, READY, position valid\n");
    bench();
    store_sim_poke(KEY135, 30000);
    bsk_journal_init(phy_sim_now);
    mount();
    while (find(0, A_SEND, 2, 0x0A) < 0 && phy_sim_now() < T0 + 3000 * MS) run_for(1 * MS);
    bsk_journal_set(true, false);                   /* after the 0x0A: t_restore_journal */
    while (status().motion_state != MOTION_MOVING && phy_sim_now() < T0 + 6000 * MS) run_for(1 * MS);
    run_for(100 * MS);
    CHECK(status().session_state == SESSION_RESTORING && status().motion_state == MOTION_MOVING, "RESTORING, moving");
    from = n_log;
    ts = phy_sim_now();
    q = cmd(CMD_FOCUS_STOP, 0);
    CHECK(accepted_then(q, ACK_COMPLETED, E_OK, NULL), "q: ACK_ACCEPTED, ACK_COMPLETED");
    CHECK(from < n_log && LOG[from].kind == A_SEND && LOG[from].frame.msg[0] == 0x1C && LOG[from].frame.len == 1 &&
              LOG[from].t == ts,
          "0x1C sent alone, at once");
    CHECK(status().session_state == SESSION_READY && entered(SESSION_READY, ts) == ts && status().motion_state == MOTION_ABORTED,
          "READY on submission of q, the motion ABORTED");
    jdrain();
    bsk_journal_set(false, false);
    a = jfind(0, "* session ", " ready");
    CHECK(a >= 0 && jfind(0, "* restore ", " end=stop") == a + 1, "'* session <t> ready' then '* restore <t> end=stop'");
    run_for(2000 * MS);
    CHECK(count_1d(from, NULL) == 0 && count_af(from) == 0, "no more 0x1D, no more AF bit");
    CHECK(status().session_state == SESSION_READY && status().position_valid && status().focus_position > 16384 &&
              status().focus_position < 30000 && status().focus_position == l135_position(&L),
          "READY, stopped on the way, position valid, read from the lens (%ld)", (long)status().focus_position);
    CHECK(g_store_sim.writes == 0, "nothing written to the store (the mark is written only on a gesture)");
}

/* The instant of the last telemetry received, 0x05 or 0x06; 0 without one. */
static uint64_t last_telemetry(void)
{
    uint64_t tl = 0;
    for (long i = find(0, A_RX, 0, 0x05); i >= 0; i = find((size_t)i + 1, A_RX, 0, 0x05)) if (LOG[i].t > tl) tl = LOG[i].t;
    for (long i = find(0, A_RX, 0, 0x06); i >= 0; i = find((size_t)i + 1, A_RX, 0, 0x06)) if (LOG[i].t > tl) tl = LOG[i].t;
    return tl;
}

/* A loss during the return to mark: as in HOMING, a failure counted, the recovery; the fake 135 silent afterwards,
 * the next three startups fail: FAULT at the fourth failure, the loss included. The journal: LOG ON after the init's
 * 0x0A (t_restore_journal). Then the fake 135 silent from the entry into RESTORING: the loss detector starts from
 * the last telemetry, as in READY; the goto, with no start within 1 s, is STALLED first: READY, then the loss.
 * Nothing is written to the store: the mark is written only on a gesture, never by a recovery. */
static void t_restore_loss(void)
{
    uint64_t tr, tlast, te;
    size_t n_rec = 0, ir;
    long a;
    printf("RESTORING, fake 135: loss during the return, failure counted, resume; mute from the entry\n");
    bench();
    store_sim_poke(KEY135, 30000);
    bsk_journal_init(phy_sim_now);
    mount();
    while (find(0, A_SEND, 2, 0x0A) < 0 && phy_sim_now() < T0 + 3000 * MS) run_for(1 * MS);
    bsk_journal_set(true, false);
    while (status().motion_state != MOTION_MOVING && phy_sim_now() < T0 + 6000 * MS) run_for(1 * MS);
    run_for(100 * MS);
    CHECK(status().session_state == SESSION_RESTORING, "RESTORING, moving");
    L.f.silent = true;
    while (status().session_state == SESSION_RESTORING && phy_sim_now() < T0 + 12000 * MS) run_for(1 * MS);
    jdrain();
    bsk_journal_set(false, false);
    a = jfind(0, "* session ", " recovering");
    CHECK(a >= 0 && jfind(0, "* restore ", " end=recovering") == a + 1, "'* session <t> recovering' then '* restore <t> "
          "end=recovering'");
    run_for(40000 * MS);
    tlast = last_telemetry();
    ir = chg_at(0, SESSION_RESTORING);
    tr = entered(SESSION_RECOVERING, 0);
    CHECK(ir + 1 < n_chg && chg[ir + 1].state == SESSION_RECOVERING && tr == tlast + 2000 * MS + 1,
          "RESTORING -> RECOVERING, 2 s after the last telemetry, without READY (%lld µs)", (long long)(tr - tlast));
    CHECK(entered(SESSION_POWERING, tr) == tr + 3000 * MS, "the resume: POWERING 3 s later");
    for (size_t k = 0; k < n_chg; k++) n_rec += chg[k].state == SESSION_RECOVERING;
    CHECK(n_rec == 3 && status().session_state == SESSION_FAULT && status().last_error == E_LOST,
          "the loss counted: three resumes, FAULT at the fourth failure (%zu)", n_rec);
    CHECK(g_store_sim.writes == 0, "nothing written to the store (the mark is written only on a gesture)");

    bench();
    store_sim_poke(KEY135, 30000);
    mount();
    while (status().session_state != SESSION_RESTORING && phy_sim_now() < T0 + 6000 * MS) run_for(1 * MS);
    te = entered(SESSION_RESTORING, 0);
    L.f.silent = true;
    run_for(5000 * MS);
    tlast = last_telemetry();
    ir = chg_at(0, SESSION_RESTORING);
    /* the 0x1D resent at 1 s and at 2 s, STALLED only at 3 s; the loss (2 s without telemetry) comes before */
    CHECK(te != 0 && ir + 1 < n_chg && chg[ir + 1].state == SESSION_RECOVERING && chg[ir + 1].t == tlast + 2000 * MS + 1 &&
              tlast + 2000 * MS + 1 < te + 3000 * MS && mv_entered(MOTION_STALLED, te) == 0,
          "mute from the entry: neither STALLED nor READY, RECOVERING 2 s after the last telemetry (%lld µs after the entry)",
          (long long)(tlast + 2000 * MS + 1 - te));
}

/* The fake 135 silent in READY: the loss, RECOVERING; it speaks again: POWERING 3 s later, the init (its homing
 * brings it back to 16384), then the end of startup; 15 s. Returns the journal entry where the recovery starts. */
static size_t silent_resume(void)
{
    uint64_t t0 = phy_sim_now();
    size_t from;
    L.f.silent = true;
    while (status().session_state != SESSION_RECOVERING && phy_sim_now() < t0 + 5000 * MS) run_for(1 * MS);
    from = n_log;
    L.f.silent = false;
    run_for(15000 * MS);
    return from;
}

/* A recovery aims at the last position read, not the mark, the 135's init retracting its motor to 16384: READY on mark
 * 20000 (increasing, one goto from 16384), a goto to 25000 arrived, the loss, the recovery: RESTORING towards 25000,
 * its direction that of the last move (from 20000 to 25000, increasing): from 16384 below, a single goto; READY at
 * 25000, the mark intact. Then the arrival side: 14000, then 15000, reached increasing; from 16384 above, the direct
 * trip would arrive decreasing: 14800 (15000 - X, X = 200) then 15000. */
static void t_restore_recovery(void)
{
    uint16_t t[4] = {0};
    size_t from, n, k;
    uint32_t g;
    printf("RESTORING, fake 135: after a loss, the last position (not the mark), arrived from the side of its direction\n");
    restore_boot(20000 | INC, 8000);
    CHECK(status().session_state == SESSION_READY && status().focus_position == 20000, "READY on the mark, 20000");
    g = cmd(CMD_FOCUS_GOTO, 25000);
    run_for(3000 * MS);
    CHECK(accepted_then(g, ACK_COMPLETED, E_OK, NULL) && status().focus_position == 25000, "a goto to 25000, arrived");
    from = silent_resume();
    n = targets_1d(from, t, 4);
    for (k = 0; k < n_chg && !(chg[k].t >= LOG[from].t && chg[k].state == SESSION_RESTORING); k++) {}
    CHECK(k < n_chg && k > 0 && chg[k - 1].state == SESSION_IDENTIFYING && k + 1 < n_chg && chg[k + 1].state == SESSION_READY,
          "RECOVERING, POWERING, IDENTIFYING, then RESTORING and READY");
    CHECK(n == 1 && t[0] == 25000 && status().session_state == SESSION_READY && status().focus_position == 25000 &&
              l135_position(&L) == 25000 && status().mark_position == 20000,
          "one 0x1D, 25000; READY at 25000, the mark intact (%zu: %u, position %ld)", n, t[0], (long)status().focus_position);
    {
        bool home = false;
        for (long i = find(from, A_RX, 0, 0x06); i >= 0 && !home; i = find((size_t)i + 1, A_RX, 0, 0x06))
            home = (LOG[i].frame.msg[3] | LOG[i].frame.msg[4] << 8) == 16384;
        CHECK(home, "the resume's init brought it back to 16384: the goto did move it");
    }
    g = cmd(CMD_FOCUS_GOTO, 14000);
    run_for(3000 * MS);
    g = cmd(CMD_FOCUS_GOTO, 15000);
    run_for(3000 * MS);
    CHECK(accepted_then(g, ACK_COMPLETED, E_OK, NULL) && status().focus_position == 15000, "14000, then 15000 increasing");
    from = silent_resume();
    n = targets_1d(from, t, 4);
    CHECK(n == 2 && t[0] == 14800 && t[1] == 15000 && status().session_state == SESSION_READY &&
              status().focus_position == 15000 && l135_position(&L) == 15000,
          "from 16384 above: 14800 then 15000; READY at 15000 (%zu: %u, %u)", n, t[0], t[1]);
    CHECK(g_store_sim.writes == 0, "nothing written to the store (the mark is written only on a gesture)");
}

/* The journal: LOG ON after the init's 0x0A (the first second of the 135's startup is full: 29 lines, t_journal). */
static void restore_logged(uint32_t v)
{
    bench();
    store_sim_poke(KEY135, v);
    bsk_journal_init(phy_sim_now);
    mount();
    while (find(0, A_SEND, 2, 0x0A) < 0 && phy_sim_now() < T0 + 3000 * MS) run_for(1 * MS);
    bsk_journal_set(true, false);
    jdrain();
    run_for(10000 * MS);
    jdrain();
    bsk_journal_set(false, false);
}

/* One line per drop, at the instant of the cut (2 ms later), and one per confirmed insertion; each before the
 * `* session` line of its transition. */
static void t_xdetect_journal(void)
{
    char want[64];
    long a, off, p, pw;
    uint64_t td, ti;
    printf("log: * xdetect <t> absent on the drop, * xdetect <t> present on the confirmed insertion\n");
    ready();
    bsk_journal_init(phy_sim_now);
    bsk_journal_set(true, false);
    jdrain();
    run_for(1500 * MS);                              /* outside the cap window in which the end of startup falls */
    jdrain();
    td = phy_sim_now() + 7 * MS + 123;
    phy_sim_run(td);
    phy_sim_d2(false);
    run_for(100 * MS);
    jdrain();
    snprintf(want, sizeof want, "* xdetect %llu absent", (unsigned long long)((td + DROP) / 1000));
    a = jfind(0, want, NULL);
    off = jfind(0, "* session ", " off");
    CHECK(a >= 0 && !strcmp(JL[a], want) && off > a, "'%s', then '* session <t> off' (%ld, %ld)", want, a, off);
    CHECK(jfind(0, "* xdetect ", NULL) == a && jfind((size_t)a + 1, "* xdetect ", NULL) < 0, "a single * xdetect line");
    l135_power(&L, phy_sim_now(), true);
    ti = phy_sim_now();
    d2(true);
    run_for(400 * MS);
    jdrain();
    snprintf(want, sizeof want, "* xdetect %llu present", (unsigned long long)((ti + D2_DEBOUNCE_US) / 1000));
    p = jfind(0, want, NULL);
    pw = jfind(0, "* session ", " powering");
    CHECK(p >= 0 && !strcmp(JL[p], want) && pw > p, "'%s', 300 ms later, then '* session <t> powering'", want);
    CHECK(jfind(0, "* xdetect ", NULL) == p && jfind((size_t)p + 1, "* xdetect ", NULL) < 0, "a single * xdetect line");
    bsk_journal_set(false, false);
}

/* A 1 ms bounce, READY, goto in flight: nothing cut, nothing changes for SESSION, one line in the journal. */
static void t_xdetect_bounce(void)
{
    char want[64];
    long b;
    uint64_t td;
    size_t from;
    uint32_t g;
    printf("XDETECT absent 1 ms during a goto: nothing cut, the SESSION unchanged, * xdetect <t> bounce\n");
    ready();
    bsk_journal_init(phy_sim_now);
    bsk_journal_set(true, false);
    run_for(1500 * MS);                              /* outside the cap window in which the end of startup falls */
    jdrain();
    g = cmd(CMD_FOCUS_GOTO, 30000);
    run_for(100 * MS);
    CHECK(status().motion_state == MOTION_MOVING, "a goto in flight");
    td = phy_sim_now();
    from = n_chg;
    phy_sim_d2(false);
    run_to(td + 1 * MS);
    phy_sim_d2(true);
    run_to(td + DROP);
    CHECK(!rest_all() && rails_up() && status().session_state == SESSION_READY && status().motion_state == MOTION_MOVING,
          "at the deadline, D2 back: nothing cut, READY, the goto continues");
    run_for(100 * MS);
    jdrain();
    snprintf(want, sizeof want, "* xdetect %llu bounce", (unsigned long long)((td + DROP) / 1000));
    b = jfind(0, want, NULL);
    CHECK(b >= 0 && !strcmp(JL[b], want), "'%s'", want);
    CHECK(jfind(0, "* xdetect ", NULL) == b && jfind((size_t)b + 1, "* xdetect ", NULL) < 0 && jfind(0, "* session ", NULL) < 0,
          "neither absence, nor presence, nor transition in the log");
    CHECK(n_chg == from, "no SESSION transition");
    run_for(3000 * MS);
    CHECK(accepted_then(g, ACK_COMPLETED, E_OK, NULL), "the goto arrives");
    bsk_journal_set(false, false);
}

/* The `* restore` lines of RESTORING, each right after the SESSION transition it belongs to: on entry, the mark, its
 * direction, X and the path (overshoot through 20200 for an unknown direction, direct for an increasing one); on
 * exit, `end=arrived`; a mark outside the limits, `skip=limit`, without RESTORING; no mark, `skip=nomark` and no
 * `* mark` line. */
static void t_restore_journal(void)
{
    long a, b, c, d;
    printf("RESTORING, fake 135: * restore on entry and on exit, after the transition\n");
    restore_logged(20000);
    a = jfind(0, "* session ", " restoring");
    b = jfind(0, "* restore ", " mark=20000 dir=unknown x=200 path=overshoot via=20200");
    c = jfind(0, "* session ", " ready");
    d = jfind(0, "* restore ", " end=arrived");
    CHECK(a >= 0 && b == a + 1, "'* session <t> restoring' then '* restore <t> mark=20000 dir=unknown x=200 path=overshoot "
          "via=20200' (%ld, %ld)", a, b);
    CHECK(c > b && d == c + 1, "'* session <t> ready' then '* restore <t> end=arrived' (%ld, %ld)", c, d);
    restore_logged(20000 | INC);
    CHECK(jfind(0, "* restore ", " mark=20000 dir=inc x=200 path=direct") >= 0 && jfind(0, "* restore ", " end=arrived") >= 0,
          "'* restore <t> mark=20000 dir=inc x=200 path=direct', 'end=arrived'");
    restore_logged(13000);
    a = jfind(0, "* session ", " ready");
    CHECK(a >= 0 && jfind(0, "* restore ", " skip=limit mark=13000") == a + 1 && jfind(0, "* session ", " restoring") < 0,
          "outside the limits: '* session <t> ready' then '* restore <t> skip=limit mark=13000'");
    bench();
    bsk_journal_init(phy_sim_now);
    mount();
    while (find(0, A_SEND, 2, 0x0A) < 0 && phy_sim_now() < T0 + 3000 * MS) run_for(1 * MS);
    bsk_journal_set(true, false);
    jdrain();
    run_for(3000 * MS);
    jdrain();
    bsk_journal_set(false, false);
    a = jfind(0, "* session ", " ready");
    CHECK(a >= 0 && jfind(0, "* restore ", " skip=nomark") == a + 1, "without a mark: '* session <t> ready' then '* restore <t> "
          "skip=nomark'");
    CHECK(jfind(0, "* mark ", NULL) < 0, "without a mark: an absence, no `* mark` line (not even load=er)");
}

/* The transitions that left the journal since the last call, without their instant ("* session powering"), one
 * after the other; the other lines counted by their beginning. */
static char TR[64][96];
static size_t n_tr, n_rail, n_bounce;

static void tr_take(void)
{
    char b[400];
    uint32_t g;
    size_t n;
    while ((n = bsk_journal_take(b, sizeof b - 1, &g)) > 0) {
        const char *t, *rest;
        b[n] = 0;
        n_rail += !strncmp(b, "* rail ", 7);
        n_bounce += !strncmp(b, "* xdetect ", 10) && strstr(b, " bounce");
        if (strncmp(b, "* session ", 10) && strncmp(b, "* motion ", 9) && strncmp(b, "* restore ", 10)) continue;
        t = strchr(b + 2, ' ');                      /* the space before the instant */
        rest = strchr(t + 1, ' ');                   /* the one after it */
        if (n_tr < sizeof TR / sizeof TR[0]) snprintf(TR[n_tr], sizeof TR[0], "%.*s%s", (int)(t - b), b, rest ? rest : "");
        n_tr++;
    }
}

/* The 135's startup under LOG ON, under a heavier load than that of the real board in its first second (its first
 * trace: `* rx <t> err=bus`, `* xdetect <t> bounce`, `* rx <t> err=framing` on top of the 29 startup lines): a FAULT
 * edge of the motor rail every 5 ms (`* rail`, under the cap, 200 per second; the journal only, the session is not
 * affected) and, once insertion is confirmed, an XDETECT bounce every 100 ms (`* xdetect <t> bounce`, under the cap;
 * nothing cut). Mark 20000 stored, direction unknown: RESTORING through the overshoot, 20200 then 20000
 * (t_restore_journal). Each startup transition is in the journal, in order, written by hand; the load lines, for their
 * part, stay capped. */
static void t_boot_load(void)
{
    static const char *const want[] = {
        "* session powering", "* session identifying", "* session restoring",
        "* restore mark=20000 dir=unknown x=200 path=overshoot via=20200",
        "* motion commanded", "* motion moving", "* motion settling", "* motion arrived",
        "* motion commanded", "* motion moving", "* motion settling", "* motion arrived",
        "* session ready", "* restore end=arrived",
    };
    const size_t n_want = sizeof want / sizeof want[0];
    uint64_t t0, tr = 0;
    unsigned edges = 0, bounces = 0, lost = 0;
    uint32_t d0;
    bool active = false;
    printf("log: the 135 start-up under load (rail FAULT, XDETECT bounces): no transition muted\n");
    bench();
    store_sim_poke(KEY135, 20000);
    bsk_journal_init(phy_sim_now);
    bsk_journal_set(true, false);
    tr_take();
    n_tr = n_rail = n_bounce = 0;
    d0 = bsk_journal_dropped();
    t0 = phy_sim_now();
    mount();
    for (unsigned i = 0; phy_sim_now() < t0 + 10000 * MS && (!tr || phy_sim_now() < tr + 1000 * MS); i++) {
        phy_sim_rail_fault(BSK_RAIL_MOTOR, active = !active);
        edges++;
        if (phy_sim_now() >= t0 + 400 * MS && i % 20 == 0) {
            phy_sim_d2(false);
            run_for(1 * MS);
            phy_sim_d2(true);
            bounces++;
        }
        run_for(5 * MS);
        tr_take();
        if (!tr && status().session_state == SESSION_READY) tr = phy_sim_now();
    }
    for (size_t k = 0; k < n_want; k++) lost += k >= n_tr || strcmp(TR[k], want[k]);
    CHECK(tr && n_tr == n_want && lost == 0, "every start-up transition, in order: %zu of %zu, %u missing or other",
          n_tr, n_want, lost);
    for (size_t k = 0; lost && k < n_tr && k < sizeof TR / sizeof TR[0]; k++) printf("    got: '%s'\n", TR[k]);
    CHECK(n_rail < edges && n_bounce < bounces && bsk_journal_dropped() - d0 >= edges - n_rail + bounces - n_bounce,
          "the load capped: %zu `* rail` of %u, %zu bounces of %u, %lu lines muted", n_rail, edges, n_bounce, bounces,
          (unsigned long)(bsk_journal_dropped() - d0));
    CHECK(wire_faults == 0 && status().focus_position == 20000, "READY on the mark, the load without effect on the wire");
    bsk_journal_set(false, false);
}

/* A host that restarts the startup in a loop (`b`, CMD_ATTACH in any state) writes one `* session <t> powering` line
 * per command, without the state machine retaining it: the journal bounds it, 30 transitions per second, the rest lost
 * and counted. One hundred CMD_ATTACH at the same instant, in READY. */
static void t_attach_loop(void)
{
    uint32_t d0;
    unsigned powering = 0;
    printf("log: CMD_ATTACH in a loop, a hundred in the second: 30 transitions written, the rest counted\n");
    ready();
    bsk_journal_init(phy_sim_now);
    bsk_journal_set(true, false);
    jdrain();
    d0 = bsk_journal_dropped();
    for (int i = 0; i < 100; i++) cmd(CMD_ATTACH, 0);
    jdrain();
    for (size_t i = 0; i < n_jl; i++) powering += !strncmp(JL[i], "* session ", 10) && strstr(JL[i], " powering");
    CHECK(powering == 30 && bsk_journal_dropped() - d0 == 70, "30 `* session <t> powering` lines, 70 lost (%u, %lu)",
          powering, (unsigned long)(bsk_journal_dropped() - d0));
    run_for(4000 * MS);
    CHECK(status().session_state == SESSION_READY, "the board restarts the session, READY");
    bsk_journal_set(false, false);
}

/* Reading the mark fails at startup (the store returns it as an error, g_store_sim.fail_get, the NVS broken on the
 * board), mark 20000 stored: the startup ends without a mark, as without one — READY at 16384, neither RESTORING nor
 * 0x1D —, but the journal says so: "* mark <t> load=er key=01030800bf087" (the 135's key, computed by hand), then
 * "* session <t> ready" followed by "* restore <t> skip=storeer", neither `nomark` nor `timeout`. The board carries
 * on: a goto arrives, nothing is written to the store. */
static void t_restore_store_error(void)
{
    long a, m;
    uint32_t g;
    printf("RESTORING, fake 135: the mark read in error, READY without return, * mark load=er, skip=storeer\n");
    bench();
    store_sim_poke(KEY135, 20000);
    g_store_sim.fail_get = true;
    bsk_journal_init(phy_sim_now);
    mount();
    while (find(0, A_SEND, 2, 0x0A) < 0 && phy_sim_now() < T0 + 3000 * MS) run_for(1 * MS);
    bsk_journal_set(true, false);
    jdrain();
    run_for(3000 * MS);
    jdrain();
    bsk_journal_set(false, false);
    CHECK(status().session_state == SESSION_READY && status().last_error == E_OK && entered(SESSION_RESTORING, 0) == 0 &&
              count_1d(0, NULL) == 0 && status().focus_position == 16384 && !status().mark_valid,
          "READY at 16384, without error, neither RESTORING nor 0x1D, no mark published");
    m = jfind(0, "* mark ", " load=er key=01030800bf087");
    a = jfind(0, "* session ", " ready");
    CHECK(m >= 0 && a > m, "'* mark <t> load=er key=01030800bf087', before READY (%ld, %ld)", m, a);
    CHECK(a >= 0 && jfind(0, "* restore ", " skip=storeer") == a + 1 && jfind(0, "* restore ", NULL) == a + 1,
          "'* session <t> ready' then '* restore <t> skip=storeer', a single `* restore` line");
    CHECK(jfind(0, "* restore ", " skip=nomark") < 0 && jfind(0, "* restore ", " skip=timeout") < 0, "neither nomark nor timeout");
    g = cmd(CMD_FOCUS_GOTO, 20000);
    run_for(3000 * MS);
    CHECK(accepted_then(g, ACK_COMPLETED, E_OK, NULL) && status().focus_position == 20000, "the board carries on: the goto arrives");
    CHECK(g_store_sim.writes == 0, "nothing written to the store");
    g_store_sim.fail_get = false;
}

/* ─────────────────────────── the init resends ─────────────────────────── */

/* The entry of the k-th frame (0: the first) sent or received of type `type`, -1 otherwise. */
static long nth(act_kind_t kind, uint8_t cls, uint8_t type, unsigned k)
{
    long i = find(0, kind, cls, type);
    while (i >= 0 && k--) i = find((size_t)i + 1, kind, cls, type);
    return i;
}

static unsigned n_sent(uint8_t cls, uint8_t type)
{
    unsigned n = 0;
    while (nth(A_SEND, cls, type, n) >= 0) n++;
    return n;
}

/* Two entries of the wire journal carry the same message (resent as is). */
static bool same_msg(long a, long b)
{
    return a >= 0 && b >= 0 && LOG[a].frame.len == LOG[b].frame.len && !memcmp(LOG[a].frame.msg, LOG[b].frame.msg, LOG[a].frame.len);
}

/* The transmissions of init request `type`: exactly `n`, the same message, the k-th at t0 + dt[k] (µs). */
static bool sends_at(uint8_t type, unsigned n, const uint64_t *dt)
{
    long a = nth(A_SEND, 2, type, 0);
    bool ok = a >= 0 && n_sent(2, type) == n;
    for (unsigned k = 1; ok && k < n; k++) {
        long b = nth(A_SEND, 2, type, k);
        ok = same_msg(a, b) && LOG[b].t == LOG[a].t + dt[k];
    }
    if (!ok) {
        printf("  0x%02X sent %u times:", type, n_sent(2, type));
        for (unsigned k = 0; nth(A_SEND, 2, type, k) >= 0; k++)
            printf(" +%llu µs", (unsigned long long)(LOG[nth(A_SEND, 2, type, k)].t - LOG[a].t));
        printf("\n");
    }
    return ok;
}

/* Line `line` of the journal, exactly. */
static bool jline(const char *line)
{
    for (size_t i = 0; i < n_jl && i < sizeof JL / sizeof JL[0]; i++)
        if (!strcmp(JL[i], line)) return true;
    printf("  missing from the log: '%s'\n", line);
    return false;
}

/* Init resends: the reply to the 0x07 lost and the reply to the 0x08 received bad are each resent at their deadline
 * (300 ms and 400 ms), the error kept in the journal, every other request sent once; the init completes, READY with
 * the identity; the journal states each resend and its cause, and no give-up. */
static void t_resend_init(void)
{
    static const uint8_t once[] = {0x01, 0x3F, 0x0B, 0x09, 0x0D, 0x10, 0x0A};
    rule_t *r07, *r08;
    long b07, b08;
    bsk_status_t s;
    char l[80];
    printf("init resends: the reply to the 0x07 lost, the one to the 0x08 received bad; resent at their deadline, init complete\n");
    bench();
    bsk_journal_init(phy_sim_now);
    bsk_journal_set(true, false);
    r07 = lose(false, 0x07, 1, PHY_SIM_LOSE);
    r08 = lose(false, 0x08, 1, PHY_SIM_GARBLE);
    mount();
    run_for(4000 * MS);
    jdrain();
    s = status();
    CHECK(r07->hit == 1 && sends_at(0x07, 2, (const uint64_t[]){0, 300 * MS}),
          "0x07: its reply lost, the same 0x07 resent at its deadline (300 ms), once");
    b08 = nth(A_SEND, 2, 0x08, 1);
    CHECK(r08->hit == 1 && b08 >= 0 && sends_at(0x08, 2, (const uint64_t[]){0, 400 * MS}) && LOG[b08].t > r08->t_hit,
          "0x08: its reply received bad, the error costs only the frame: the same 0x08 resent at its deadline (400 ms), "
          "once");
    CHECK(jfind(0, "* rx ", " err=framing") >= 0, "the reception error stays in the log: '* rx <t> err=framing'");
    for (size_t k = 0; k < sizeof once; k++) CHECK(n_sent(2, once[k]) == 1, "0x%02X sent once", once[k]);
    CHECK(s.session_state == SESSION_READY && s.lens_id_product == 8 && !strcmp(s.lens_name, "SAMYANG AF 135mm F1.8") &&
              (s.capabilities & CAP_APERTURE) && entered(SESSION_RECOVERING, 0) == 0,
          "READY without resume: the identity, the name and the aperture range published");
    b07 = nth(A_SEND, 2, 0x07, 1);
    snprintf(l, sizeof l, "* resend %llu msg=07 n=2 why=timeout", (unsigned long long)(b07 >= 0 ? LOG[b07].t / 1000 : 0));
    CHECK(jline(l), "log: the resend of the 0x07, its cause the deadline");
    snprintf(l, sizeof l, "* resend %llu msg=08 n=2 why=timeout", (unsigned long long)(b08 >= 0 ? LOG[b08].t / 1000 : 0));
    CHECK(jline(l), "log: the resend of the 0x08, its cause the deadline");
    CHECK(jfind(0, "* resend ", "giveup") < 0, "no give-up");
}

/* Three failures: giving up, each request according to its rule (the 0x07 tolerated, the 0x0B required). */
static void t_resend_init_3(void)
{
    rule_t *r;
    bsk_status_t s;
    char l[80];
    long c;
    printf("init resends: three replies lost or bad, the previous behavior\n");

    bench();                                        /* 0x07: tolerated, the init goes on without identity */
    bsk_journal_init(phy_sim_now);
    bsk_journal_set(true, false);
    r = lose(false, 0x07, 3, PHY_SIM_LOSE);
    mount();
    run_for(4000 * MS);
    jdrain();
    s = status();
    CHECK(r->hit == 3 && sends_at(0x07, 3, (const uint64_t[]){0, 300 * MS, 600 * MS}),
          "0x07 without reply: three sends, each at the deadline of the previous one");
    c = nth(A_SEND, 2, 0x07, 2);
    CHECK(c >= 0 && nth(A_SEND, 2, 0x3F, 0) >= 0 && LOG[nth(A_SEND, 2, 0x3F, 0)].t == LOG[c].t + 300 * MS,
          "… then the 0x3F, at the deadline of the third");
    CHECK(s.session_state == SESSION_READY && s.lens_id_product == 0 && !strcmp(s.lens_name, "SAMYANG AF 135mm F1.8"),
          "READY, without identity from the 0x07 (tolerated, std.c:334-335), recognized by its name");
    snprintf(l, sizeof l, "* resend %llu msg=07 giveup why=timeout", (unsigned long long)(c >= 0 ? (LOG[c].t + 300 * MS) / 1000 : 0));
    CHECK(jline(l), "log: the give-up of the 0x07, at the deadline of the third send");

    bench();                                        /* 0x0B: required, the sequence stops (init_end) */
    r = lose(false, 0x0B, 3, PHY_SIM_GARBLE);
    mount();
    run_for(8000 * MS);
    c = nth(A_SEND, 2, 0x0B, 2);
    CHECK(r->hit == 3 && c >= 0 && n_sent(2, 0x0B) == 4 && nth(A_SEND, 2, 0x09, 0) > nth(A_SEND, 2, 0x01, 1) &&
              nth(A_SEND, 2, 0x01, 1) > c,
          "0x0B bad three times: three sends, then no more init request in this session");
    {
        uint64_t te = c >= 0 ? LOG[c].t + 300 * MS : 0;   /* the deadline of the third send (init_ms) */
        CHECK(c >= 0 && LOG[c].t - LOG[nth(A_SEND, 2, 0x0B, 0)].t == 600 * MS && r->t_hit < te &&
                  count_sent(0, te, 0x03) == 0 && count_sent(te, te + 17 * MS, 0x03) >= 1,
              "each send at the deadline of the previous one (300 ms), the loop started at the deadline of the third (init_end), not on "
              "its bad reply");
        /* the 135 opens its stream only at the 0x0A (samyang.md § 2.3): no 0x05, not served, counted */
        CHECK(entered(SESSION_RECOVERING, 0) == te + 500 * MS + 300 * MS && entered(SESSION_READY, 0) > 0 &&
                  status().session_state == SESSION_READY,
              "… without flow, not served: RECOVERING (500 + 300 ms), then the resume, init complete, READY");
    }
}

/* The 0x0A and the 0x10 never resent: their response lost, each ends at its deadline. */
static void t_resend_never(void)
{
    rule_t *r;
    long i;
    printf("init resends: neither the 0x0A nor the 0x10, their reply lost\n");

    bench();
    r = lose(false, 0x0A, 1, PHY_SIM_LOSE);
    mount();
    run_for(15000 * MS);
    CHECK(r->hit == 1 && n_sent(2, 0x0A) == 1, "0x0A: its reply lost, never resent");
    i = find(0, A_SEND, 1, 0x1C);
    CHECK(i >= 0 && LOG[i].t == LOG[nth(A_SEND, 2, 0x0A, 0)].t + 400 * MS && nth(A_SEND, 2, 0x10, 1) >= 0 &&
              LOG[nth(A_SEND, 2, 0x10, 1)].frame.msg[1] == 0x08 && status().session_state == SESSION_READY,
          "… init not done: at its deadline, the driver's homing (0x1C, 0x10 08), READY");

    bench();
    r = lose(false, 0x10, 1, PHY_SIM_LOSE);
    mount();
    run_for(20000 * MS);
    i = nth(A_SEND, 2, 0x10, 0);
    CHECK(r->hit == 1 && i >= 0 && LOG[i].frame.msg[1] == 0x1F && nth(A_SEND, 2, 0x01, 1) >= 0 &&
              count_sent(0, LOG[nth(A_SEND, 2, 0x01, 1)].t, 0x10) == 1 && count_sent(0, LOG[nth(A_SEND, 2, 0x01, 1)].t, 0x0A) == 0,
          "0x10 1F: its reply lost, never resent, no 0x0A");
    /* at its deadline, 8 s, init_end; the 135 opens its stream only at the 0x0A: not served, counted, the recovery */
    CHECK(i >= 0 && entered(SESSION_RECOVERING, 0) == LOG[i].t + 8000 * MS + 500 * MS + 300 * MS &&
              status().session_state == SESSION_READY,
          "… at its deadline (8 s), init_end, not served (500 + 300 ms), RECOVERING, then the resume, READY");
}

/* ─────────────────────────── the goto resend ─────────────────────────── */

/* The entry of the k-th 0x04 frame that carries a 0x1D, since entry `from` of the wire journal; -1 otherwise. */
static long nth_1d(size_t from, unsigned k)
{
    for (size_t i = from; i < n_log && i < LOG_CAP; i++)
        if (LOG[i].kind == A_SEND && LOG[i].frame.msg[0] == 0x04 && LOG[i].frame.len == 19 && LOG[i].frame.msg[14] == 0x1D &&
            k-- == 0)
            return (long)i;
    return -1;
}

/* The 0x04 of the first pair sent at `t` or later, since entry `from`; -1 otherwise. */
static long pair_at(size_t from, uint64_t t)
{
    for (size_t i = from; i < n_log && i < LOG_CAP; i++)
        if (LOG[i].kind == A_SEND && LOG[i].frame.msg[0] == 0x04 && LOG[i].t >= t) return (long)i;
    return -1;
}

static bool same_1d(long a, long b) { return a >= 0 && b >= 0 && !memcmp(LOG[a].frame.msg + 14, LOG[b].frame.msg + 14, 5); }

/* A lost 0x1D is resent as is at 1 s, on the 0x04 of the pair due then, and the goto arrives; three lost, the third
 * send at 2 s, the goto ends ACK_FAILED E_STALL and MOTION STALLED at 3 s. Each resend and the give-up are in the
 * journal. */
static void t_resend_goto(void)
{
    rule_t *r;
    size_t from, m0;
    uint64_t t0, tf;
    uint32_t q;
    long a, b, c;
    char l[80];
    printf("goto: the 0x1D lost, resent at 1 s, arrival; three lost, STALLED at 3 s\n");
    ready();
    bsk_journal_init(phy_sim_now);
    bsk_journal_set(true, false);
    jdrain();
    r = lose(true, 0x1D, 1, PHY_SIM_LOSE);
    from = n_log;
    m0 = n_mchg;
    t0 = phy_sim_now();
    q = cmd(CMD_FOCUS_GOTO, 20000);
    run_for(4000 * MS);
    jdrain();
    a = nth_1d(from, 0);
    b = nth_1d(from, 1);
    CHECK(r->hit == 1 && a >= 0 && a == pair_at(from, t0) && b >= 0 && b == pair_at(from, t0 + 1000 * MS) && same_1d(a, b) &&
              nth_1d(from, 2) < 0,
          "the 0x1D lost: the same, on the first pair after 1 s without start or ack, once");
    CHECK(b >= 0 && (LOG[b - 1].frame.msg[0] == 0x03 && (LOG[b - 1].frame.msg[13] & 0x10)) && count_af(from) == 60,
          "the AF bit held 30 pairs at each send, as at the first (%zu)", count_af(from));
    CHECK(accepted_then(q, ACK_COMPLETED, E_OK, NULL) && motion_seq(m0, MV_FULL, 4) && status().focus_position == 20000 &&
              l135_position(&L) == 20000,
          "then the arrival: COMMANDED, MOVING, SETTLING, ARRIVED, at 20000");
    snprintf(l, sizeof l, "* resend %llu msg=1D n=2 why=timeout", (unsigned long long)((t0 + 1000 * MS) / 1000));
    CHECK(jline(l), "log: the resend of the 0x1D, at 1 s");

    ready();
    bsk_journal_init(phy_sim_now);
    bsk_journal_set(true, false);
    jdrain();
    r = lose(true, 0x1D, 3, PHY_SIM_LOSE);
    from = n_log;
    m0 = n_mchg;
    t0 = phy_sim_now();
    q = cmd(CMD_FOCUS_GOTO, 20000);
    run_for(4000 * MS);
    jdrain();
    c = nth_1d(from, 2);
    CHECK(r->hit == 3 && nth_1d(from, 1) == pair_at(from, t0 + 1000 * MS) && c >= 0 && c == pair_at(from, t0 + 2000 * MS) &&
              nth_1d(from, 3) < 0,
          "three 0x1D lost: three sends, at 0, 1 and 2 s, not a fourth");
    CHECK(accepted_then(q, ACK_FAILED, E_STALL, &tf) && tf == t0 + 3000 * MS && mv_entered(MOTION_STALLED, t0) == t0 + 3000 * MS &&
              status().session_state == SESSION_READY && l135_position(&L) == 16384,
          "STALLED, ACK_FAILED E_STALL, at exactly 3 s: the end of the third window; READY; the lens has not moved");
    snprintf(l, sizeof l, "* resend %llu msg=1D giveup why=timeout", (unsigned long long)((t0 + 3000 * MS) / 1000));
    CHECK(jline(l), "log: the give-up of the 0x1D, at 3 s");
}

/* A received 0x1D is never resent: the 135 starts, or acknowledges it (1D 00 for a target equal to its position,
 * samyang.md § 4.3), well before 1 s. A resend would evict it and receive 1D 00: a false arrival. */
static void t_resend_goto_none(void)
{
    static const uint8_t mv_settle[] = {MOTION_COMMANDED, MOTION_SETTLING, MOTION_ARRIVED};
    size_t from, m0;
    uint32_t q;
    printf("goto: a received 0x1D is never resent, a target equal to the position included\n");
    ready();
    from = n_log;
    m0 = n_mchg;
    q = cmd(CMD_FOCUS_GOTO, 20000);
    run_for(5000 * MS);
    CHECK(nth_1d(from, 0) >= 0 && nth_1d(from, 1) < 0 && accepted_then(q, ACK_COMPLETED, E_OK, NULL) &&
              motion_seq(m0, MV_FULL, 4),
          "a goto: a single 0x1D, ARRIVED");
    from = n_log;
    m0 = n_mchg;
    q = cmd(CMD_FOCUS_GOTO, 20000);
    run_for(5000 * MS);
    CHECK(nth_1d(from, 0) >= 0 && nth_1d(from, 1) < 0 && accepted_then(q, ACK_COMPLETED, E_OK, NULL) &&
              motion_seq(m0, mv_settle, 3),
          "the target equal to the position: a single 0x1D, ack 1D 00, SETTLING, ARRIVED");
}

/* ─────────────────────────── the stop watch ─────────────────────────── */

/* The entry of the k-th 0x1C sent since `from`; -1 otherwise. */
static long nth_1c(size_t from, unsigned k)
{
    for (size_t i = from; i < n_log && i < LOG_CAP; i++)
        if (LOG[i].kind == A_SEND && LOG[i].frame.cls == 1 && LOG[i].frame.msg[0] == 0x1C && k-- == 0) return (long)i;
    return -1;
}

/* A 0x06 received since `from` followed by the ack `a v` (samyang.md § 4.4). */
static long ack_rx(size_t from, uint8_t a, uint8_t v)
{
    for (size_t i = from; i < n_log && i < LOG_CAP; i++) {
        const bsk_frame_t *f = &LOG[i].frame;
        if (LOG[i].kind != A_RX || f->msg[0] != 0x06) continue;
        for (size_t k = 40; k + 1 < f->len; k += 2)
            if (f->msg[k] == a && f->msg[k + 1] == v) return (long)i;
    }
    return -1;
}

/* READY, a goto from 16384 to 30700 (1.45 s of motion), moving for 50 ms. */
static void moving_30700(void)
{
    ready();
    (void)cmd(CMD_FOCUS_GOTO, 30700);
    while (status().motion_state != MOTION_MOVING && phy_sim_now() < T0 + 10000 * MS) run_for(1 * MS);
    run_for(50 * MS);
}

/* q during a goto: the 0x1C lost, neither ack nor stillness at 1.5 s (the 135 rolls on to 30700, arrived 1.45 s after
 * the start, still 300 ms later), the same 0x1C, then the stop acknowledged, 1C 00; received: 1C 00, never resent; q
 * when stopped, its ack lost: stillness ends the watch, never resent; leaving the session forgets it. */
static void t_resend_stop(void)
{
    rule_t *r;
    size_t from;
    uint64_t tq;
    uint32_t q;
    long b;
    char l[80];
    printf("q: the 0x1C lost, resent at 1.5 s, 1C 00; received: never; the ack lost, motionless: never\n");
    moving_30700();
    bsk_journal_init(phy_sim_now);
    bsk_journal_set(true, false);
    jdrain();
    r = lose(true, 0x1C, 1, PHY_SIM_LOSE);
    from = n_log;
    tq = phy_sim_now();
    q = cmd(CMD_FOCUS_STOP, 0);
    run_for(6000 * MS);
    jdrain();
    b = nth_1c(from, 1);
    CHECK(r->hit == 1 && nth_1c(from, 0) >= 0 && LOG[nth_1c(from, 0)].t == tq && b >= 0 && LOG[b].t == tq + 1500 * MS &&
              nth_1c(from, 2) < 0,
          "the 0x1C lost: the same at exactly 1.5 s, once");
    CHECK(b >= 0 && ack_rx((size_t)b, 0x1C, 0x00) >= 0 && accepted_then(q, ACK_COMPLETED, E_OK, NULL),
          "then the stop acked, 1C 00; q: ACK_COMPLETED");
    snprintf(l, sizeof l, "* resend %llu msg=1C n=2 why=timeout", (unsigned long long)((tq + 1500 * MS) / 1000));
    CHECK(jline(l), "log: the resend of the 0x1C, at 1.5 s");

    moving_30700();
    from = n_log;
    (void)cmd(CMD_FOCUS_STOP, 0);
    run_for(6000 * MS);
    CHECK(nth_1c(from, 0) >= 0 && nth_1c(from, 1) < 0 && ack_rx(from, 0x1C, 0x00) >= 0 && l135_position(&L) < 30700,
          "the 0x1C received: 1C 00, stopped on the way, never resent");

    ready();
    r = lose(false, 0x1C, 1, PHY_SIM_LOSE);
    from = n_log;
    (void)cmd(CMD_FOCUS_STOP, 0);
    run_for(6000 * MS);
    CHECK(r->hit == 1 && nth_1c(from, 0) >= 0 && nth_1c(from, 1) < 0 && ack_rx(from, 0x1C, 0x00) < 0,
          "at the stop, its ack 1C 00 lost: stillness is enough, never resent");

    moving_30700();                                 /* the session left: the watch forgotten with it */
    r = lose(true, 0x1C, 1, PHY_SIM_LOSE);
    from = n_log;
    (void)cmd(CMD_FOCUS_STOP, 0);
    run_for(100 * MS);
    (void)cmd(CMD_ATTACH, 0);
    run_for(5000 * MS);
    CHECK(r->hit == 1 && entered(SESSION_POWERING, T0 + 1) > 0 && status().session_state == SESSION_READY &&
              nth_1c(from, 1) < 0,
          "the 0x1C lost, then a new session (CMD_ATTACH): never resent");
}

/* ─────────────────────────── loss, recovery, fault ─────────────────────────── */

/* A lens moving towards a target, with a mark stored, loses power. The fake 135 READY at 16384; a goto to 20000, the
 * mark set there (CMD_SET_MARK, here: 20000, direction increasing, the value 0x14E20); a goto to 28000, and the power
 * cut in mid-motion (l135_power): it goes silent. The loss 2 s after its last telemetry (plus 1 µs, on_frame), the goto
 * in flight ended ACK_FAILED E_LOST at that instant; power comes back 1 s later (a choice of the test: a brief cut, the
 * lens powered back on while waiting for the recovery); POWERING 3 s after the loss, the handshake, the init of a cold
 * lens (its homing brings it back to 16384), then RESTORING: a recovery aims at the target of the goto that was in
 * flight, 28000, not the mark (by design); arrival increasing (from 20000 towards 28000), above 16384: on the right
 * side, a single goto, 28000; READY at 28000, the mark intact. Nothing other than the mark set is written to the
 * store. */
static void t_power_loss_restore(void)
{
    uint16_t t[4] = {0};
    uint32_t g, mk, v = 0;
    uint64_t toff, tl, tr, tf = 0, ton;
    size_t from, n, k;
    bool home = false;
    printf("power loss in the middle of a goto, a stored mark: loss, resume, init, RESTORING, the goto's target (§ 13)\n");
    ready();
    g = cmd(CMD_FOCUS_GOTO, 20000);
    run_for(3000 * MS);
    CHECK(accepted_then(g, ACK_COMPLETED, E_OK, NULL) && status().focus_position == 20000, "at 20000");
    mk = cmd(CMD_SET_MARK, BSK_MARK_HERE);
    run_for(100 * MS);
    CHECK(accepted_then(mk, ACK_COMPLETED, E_OK, NULL) && store_sim_peek(KEY135, &v) && v == 0x14E20 && g_store_sim.writes == 1,
          "the mark stored under " KEY135 ": 20000, increasing, 0x14E20 (0x%X)", v);
    g = cmd(CMD_FOCUS_GOTO, 28000);
    while (status().motion_state != MOTION_MOVING && phy_sim_now() < T0 + 20000 * MS) run_for(1 * MS);
    run_for(100 * MS);
    CHECK(status().motion_state == MOTION_MOVING && l135_position(&L) > 20000 && l135_position(&L) < 28000,
          "moving towards 28000 (%ld)", (long)l135_position(&L));
    toff = phy_sim_now();
    l135_power(&L, toff, false);
    while (status().session_state != SESSION_RECOVERING && phy_sim_now() < toff + 5000 * MS) run_for(1 * MS);
    tl = last_telemetry();
    tr = entered(SESSION_RECOVERING, toff);
    CHECK(tl <= toff && tr == tl + 2000 * MS + 1, "the loss: RECOVERING 2 s after the last telemetry (%lld µs)",
          (long long)(tr - tl));
    CHECK(accepted_then(g, ACK_FAILED, E_LOST, &tf) && tf == tr && status().motion_state == MOTION_IDLE,
          "the goto in flight: ACK_FAILED, E_LOST, on entering RECOVERING; the motion forgotten");
    ton = tr + 1000 * MS;
    run_to(ton);
    from = n_log;
    l135_power(&L, ton, true);
    run_for(15000 * MS);
    CHECK(entered(SESSION_POWERING, tr) == tr + 3000 * MS, "the resume: POWERING 3 s after the loss");
    for (k = 0; k < n_chg && chg[k].t < tr; k++) {}
    CHECK(n_chg == k + 5 && chg[k].state == SESSION_RECOVERING && chg[k + 1].state == SESSION_POWERING &&
              chg[k + 2].state == SESSION_IDENTIFYING && chg[k + 3].state == SESSION_RESTORING && chg[k + 4].state == SESSION_READY,
          "RECOVERING, POWERING, IDENTIFYING, RESTORING, READY, and nothing else (%zu changes)", n_chg - k);
    CHECK(find(from, A_SEND, 2, 0x01) >= 0 && find((size_t)find(from, A_SEND, 2, 0x01), A_RX, 0, 0x01) >= 0 &&
              find(from, A_SEND, 2, 0x0A) >= 0,
          "a new init: the 0x01 answered, up to the 0x0A");
    for (long i = find(from, A_RX, 0, 0x06); i >= 0 && !home; i = find((size_t)i + 1, A_RX, 0, 0x06))
        home = (LOG[i].frame.msg[3] | LOG[i].frame.msg[4] << 8) == 16384;
    CHECK(home, "the resume's init brought it back to 16384");
    n = targets_1d(from, t, 4);
    CHECK(n == 1 && t[0] == 28000, "RESTORING: one 0x1D, 28000, the target of the lost goto, from the right side (%zu: %u)", n, t[0]);
    CHECK(status().session_state == SESSION_READY && status().motion_state == MOTION_ARRIVED && status().position_valid &&
              status().focus_position == 28000 && l135_position(&L) == 28000 && status().mark_valid &&
              status().mark_position == 20000 && status().last_error == E_OK,
          "READY at 28000, ARRIVED (%ld), the mark intact at 20000", (long)status().focus_position);
    CHECK(g_store_sim.writes == 1 && n_acks == 6, "nothing more written to the store (the mark is written only on a gesture), no more ack (%zu)", n_acks);
    CHECK(!any_40() && lens_clean() && bsk_bench_refused() == refused0, "no 0x40, no refusal, nothing off-model");
}

/* The exit commands in RECOVERING: CMD_DETACH refused, E_BUSY, as during a startup; CMD_CLEAR_FAULT without effect
 * outside FAULT; CMD_ATTACH, POWERING at once, the counter at zero. The fake 135 silent: each attempt fails (six 0x01,
 * the soft reset). Three failures counted, the third recovery: CMD_ATTACH restarts there with a counter at zero, four
 * attempts (24 0x01) before the FAULT, where a kept counter would leave only one (6). */
static void t_recovering_cmds(void)
{
    uint32_t q;
    uint64_t tr, tc;
    size_t nr = 0, from;
    printf("RECOVERING: CMD_DETACH refused, CMD_CLEAR_FAULT without effect, CMD_ATTACH POWERING and counter at zero\n");
    bench();
    L.f.silent = true;
    mount();
    while (status().session_state != SESSION_RECOVERING && phy_sim_now() < T0 + 10000 * MS) run_for(1 * MS);
    tr = entered(SESSION_RECOVERING, 0);
    run_for(1000 * MS);
    from = n_log;
    q = cmd(CMD_DETACH, 0);
    CHECK(rejected(q, E_BUSY) && status().session_state == SESSION_RECOVERING, "CMD_DETACH in RECOVERING: E_BUSY, still RECOVERING");
    q = cmd(CMD_CLEAR_FAULT, 0);
    CHECK(accepted_then(q, ACK_COMPLETED, E_OK, NULL) && status().session_state == SESSION_RECOVERING,
          "CMD_CLEAR_FAULT in RECOVERING: ACK_COMPLETED, still RECOVERING");
    CHECK(quiet_from(from), "neither one does anything on the wire");
    run_for(2500 * MS);
    CHECK(tr != 0 && entered(SESSION_OFF, tr) == 0 && entered(SESSION_POWERING, tr) == tr + 3000 * MS,
          "the resume runs its course: POWERING 3 s after RECOVERING, never OFF");
    while (phy_sim_now() < T0 + 30000 * MS) {
        nr = 0;
        for (size_t k = 0; k < n_chg; k++) nr += chg[k].state == SESSION_RECOVERING;
        if (nr == 3 && status().session_state == SESSION_RECOVERING) break;
        run_for(1 * MS);
    }
    CHECK(nr == 3 && status().session_state == SESSION_RECOVERING, "three failures counted: the third resume");
    tc = phy_sim_now();
    q = cmd(CMD_ATTACH, 0);
    CHECK(accepted_then(q, ACK_COMPLETED, E_OK, NULL) && status().session_state == SESSION_POWERING &&
              entered(SESSION_POWERING, tc) == tc,
          "CMD_ATTACH in RECOVERING: POWERING at once, ACK_COMPLETED");
    CHECK(tries_to_fault() == 24, "counter at zero: four tries of six 0x01 before the FAULT");
}

/* The barrel button outside READY (a press begun outside READY is forgotten, any exit from READY forgets the press
 * along with the session). The fake 135 publishes its button in each 0x05 (lens135.c, offset 64 bit 3); left
 * powered, streaming (t_powered), its 0x05 are read as soon as the loop starts with the init's 0x10 (IDENTIFYING).
 * (1) Born and released in IDENTIFYING, during the init's 0x10: a `* btn … result=ignore why=identifying` line,
 * neither mark nor goto. (2) Born in READY, then CMD_ATTACH (READY -> POWERING); the button held, released in the
 * READY of the next session, 3 s after the press: the press of the session left is forgotten, the one the next
 * session sees is born at its first 0x05, in IDENTIFYING, and it is ignored; a press born in READY and released 3 s
 * later would set the mark (long press). */
static void t_button_outside(void)
{
    long i10;
    uint64_t tp;
    bool ok_ready;
    printf("button: pressed and released in IDENTIFYING; pressed in READY, released after leaving READY: ignored\n");
    bench();
    bsk_journal_init(phy_sim_now);
    l135_start_powered(&L, phy_sim_now(), true, false);
    d2(true);
    for (i10 = -1; i10 < 0 && phy_sim_now() < T0 + 3000 * MS; i10 = find(0, A_SEND, 2, 0x10)) run_for(1 * MS);
    run_for(100 * MS);
    bsk_journal_set(true, false);
    jdrain();
    CHECK(i10 >= 0 && status().session_state == SESSION_IDENTIFYING, "the init's 0x10 in flight: IDENTIFYING");
    L.in.button = true;
    run_for(300 * MS);
    L.in.button = false;
    run_for(50 * MS);
    CHECK(status().session_state == SESSION_IDENTIFYING, "released still in IDENTIFYING");
    jdrain();
    CHECK(jfind(0, "* btn ", NULL) >= 0 && jfind(0, "* btn ", " press=short result=ignore why=identifying") == jfind(0, "* btn ", NULL) &&
              jfind((size_t)jfind(0, "* btn ", NULL) + 1, "* btn ", NULL) < 0,
          "one line: '* btn <t> press=short result=ignore why=identifying'");
    bsk_journal_set(false, false);
    run_for(4000 * MS);
    CHECK(status().session_state == SESSION_READY && !status().mark_valid && g_store_sim.writes == 0 && acks_of(BSK_SEQ_BOARD) == 0,
          "READY: no mark set, no goto from the button");

    bsk_journal_set(true, false);
    jdrain();
    tp = phy_sim_now();
    L.in.button = true;
    run_for(200 * MS);
    (void)cmd(CMD_ATTACH, 0);
    while (status().session_state != SESSION_READY && phy_sim_now() < tp + 3000 * MS) run_for(1 * MS);
    ok_ready = status().session_state == SESSION_READY && entered(SESSION_POWERING, tp) != 0;
    run_to(tp + 3000 * MS);
    L.in.button = false;
    run_for(50 * MS);
    jdrain();
    bsk_journal_set(false, false);
    CHECK(ok_ready && status().session_state == SESSION_READY, "a new session, READY before the release");
    CHECK(jfind(0, "* btn ", NULL) >= 0 && jfind(0, "* btn ", " result=ignore why=identifying") == jfind(0, "* btn ", NULL) &&
              jfind((size_t)jfind(0, "* btn ", NULL) + 1, "* btn ", NULL) < 0,
          "one line: '* btn <t> press=… result=ignore why=identifying'");
    CHECK(!status().mark_valid && g_store_sim.writes == 0 && acks_of(BSK_SEQ_BOARD) == 0, "no mark set, no goto from the button");
}

/* RESTORING against the fake 135: mark 20000 stored, its read never returned (the store holds it back,
 * g_store_sim.hold). The cold 135 publishes its stream only after its 0x0A (lens135.c: the stream set by the 0x0A):
 * the end of startup is its first 0x05 (S_FIRST05, S_PROBE05); READY 500 ms after it (MARK_WAIT_MS), without
 * RESTORING nor 0x1D, `* restore <t> skip=timeout`; the read returned afterwards restarts nothing. */
static void t_restore_expired(void)
{
    uint16_t t[4] = {0};
    long i0a, r0a, f05;
    printf("RESTORING, fake 135: the mark read never answered, READY at 500 ms without return\n");
    bench();
    store_sim_poke(KEY135, 20000);
    g_store_sim.hold = true;
    bsk_journal_init(phy_sim_now);
    mount();
    while (find(0, A_SEND, 2, 0x0A) < 0 && phy_sim_now() < T0 + 3000 * MS) run_for(1 * MS);
    bsk_journal_set(true, false);
    jdrain();
    run_for(2000 * MS);
    jdrain();
    bsk_journal_set(false, false);
    i0a = find(0, A_SEND, 2, 0x0A);
    r0a = i0a >= 0 ? find((size_t)i0a, A_RX, 0, 0x0A) : -1;
    f05 = r0a > 0 ? find((size_t)r0a, A_RX, 0, 0x05) : -1;
    CHECK(f05 > 0 && find(0, A_RX, 0, 0x05) == f05 && entered(SESSION_READY, 0) == LOG[f05].t + 500 * MS &&
              entered(SESSION_RESTORING, 0) == 0,
          "READY 500 ms after the first 0x05, which follows the reply to the 0x0A, without RESTORING");
    CHECK(jfind(0, "* restore ", " skip=timeout") >= 0 && jfind(0, "* restore ", NULL) == jfind(0, "* restore ", " skip=timeout"),
          "'* restore <t> skip=timeout'");
    store_sim_flush();
    g_store_sim.hold = false;
    run_for(3000 * MS);
    CHECK(targets_1d(0, t, 4) == 0 && status().session_state == SESSION_READY && status().focus_position == 16384 &&
              status().motion_state == MOTION_IDLE && status().mark_valid && status().mark_position == 20000,
          "the read answered afterwards: the mark published, no 0x1D, still at 16384");
    CHECK(g_store_sim.writes == 0, "nothing written to the store (the mark is written only on a gesture)");
}

/* RESTORING against the fake 135 stuck after its init (frozen_position: the motor commanded, the position does not
 * change): mark 20000, increasing, on the right side from 16384: a goto to 20000; neither start nor ack: the same
 * 0x1D at 1 s and at 2 s, STALLED at 3 s; READY at the same instant, position valid, 16384;
 * `* restore <t> end=stall`. */
static void t_restore_blocked(void)
{
    uint16_t t[4] = {0};
    uint64_t tr, ts;
    size_t n;
    printf("RESTORING, fake 135 stuck: the 0x1D three times, STALLED at 3 s, READY, position valid\n");
    bench();
    store_sim_poke(KEY135, 20000 | INC);
    bsk_journal_init(phy_sim_now);
    mount();
    while (find(0, A_SEND, 2, 0x0A) < 0 && phy_sim_now() < T0 + 3000 * MS) run_for(1 * MS);
    L.f.frozen_position = true;                     /* after its homing, at 16384: stuck there */
    bsk_journal_set(true, false);
    jdrain();
    run_for(6000 * MS);
    jdrain();
    bsk_journal_set(false, false);
    tr = entered(SESSION_RESTORING, 0);
    ts = mv_entered(MOTION_STALLED, 0);
    n = targets_1d(0, t, 4);
    CHECK(tr != 0 && ts == tr + 3000 * MS && entered(SESSION_READY, 0) == ts,
          "STALLED 3 s after entering RESTORING, READY at the same instant");
    CHECK(n == 3 && t[0] == 20000 && t[1] == 20000 && t[2] == 20000, "the 0x1D three times, 20000 (%zu)", n);
    CHECK(status().session_state == SESSION_READY && status().position_valid && status().focus_position == 16384 &&
              l135_position(&L) == 16384,
          "READY, position valid, 16384 (%ld)", (long)status().focus_position);
    CHECK(jfind(0, "* restore ", " end=stall") >= 0, "'* restore <t> end=stall'");
    CHECK(n_acks == 0 && g_store_sim.writes == 0, "no ack, nothing written to the store (the mark is written only on a gesture)");
}

/* A host goto towards the stuck fake 135 (frozen_position): neither start nor ack within 1 s, the 0x1D resent at 1 s
 * and at 2 s; the 135 acknowledges with `1D 00` the 0x1D evicted by the resend (samyang.md § 4.4): this is not an
 * arrival. STALLED at 3 s, ACK_FAILED E_STALL; never ACK_COMPLETED for a lens that has not moved. */
static void t_goto_blocked(void)
{
    uint32_t g;
    uint64_t tg, tf = 0;
    size_t from;
    printf("goto to the stuck fake 135: the ack of the evicted 0x1D is not an arrival, STALLED at 3 s\n");
    ready();
    L.f.frozen_position = true;
    from = n_log;
    tg = phy_sim_now();
    g = cmd(CMD_FOCUS_GOTO, 20000);
    run_for(5000 * MS);
    CHECK(count_1d(from, NULL) == 3 && ack_rx(from, 0x1D, 0x00) >= 0, "the 0x1D three times; a 1D 00 received (the evicted one)");
    CHECK(accepted_then(g, ACK_FAILED, E_STALL, &tf) && tf == tg + 3000 * MS && status().motion_state == MOTION_STALLED,
          "ACK_FAILED, E_STALL, at 3 s; STALLED");
    CHECK(mv_entered(MOTION_ARRIVED, tg) == 0 && mv_entered(MOTION_SETTLING, tg) == 0, "never SETTLING nor ARRIVED");
    CHECK(status().focus_position == 16384 && l135_position(&L) == 16384 && status().session_state == SESSION_READY,
          "READY, still at 16384");
    L.f.frozen_position = false;
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        fprintf(stderr, "usage: test_session135 <lens traces directory>\n");
        return 2;
    }
    const char *traces = argv[1];
    duration_guard_arm();
    t_cold_start(traces);
    t_powered();
    t_silent();
    t_loss();
    t_d2_during_10();
    t_lines_boot();
    t_lines_off();
    t_lines_recovering();
    t_goto();
    t_pair_phase();
    t_goto_twice();
    t_goto_limit();
    t_move();
    t_stop_goto();
    t_stop_ready();
    t_stop_powering();
    t_busy();
    t_button();
    t_detach_attach();
    t_attach_restart();
    t_attach_no_d2();
    t_fault();
    t_d2_goto();
    t_xdetect();
    t_xdetect_attach();
    t_xdetect_recovery();
    t_xdetect_full();
    t_journal();
    t_journal_rejected();
    t_ring_window();
    t_ring_custom();
    t_ring_custom_resume();
    t_ring_af();
    t_log_all_minute();
    t_capture_bus();
    t_sony_late_55();
    t_rx_window();
    t_restore_paths();
    t_restore_none();
    t_restore_stop();
    t_restore_loss();
    t_restore_recovery();
    t_restore_journal();
    t_boot_load();
    t_attach_loop();
    t_restore_store_error();
    t_xdetect_journal();
    t_xdetect_bounce();
    t_resend_init();
    t_resend_init_3();
    t_resend_never();
    t_resend_goto();
    t_resend_goto_none();
    t_resend_stop();
    t_power_loss_restore();
    t_recovering_cmds();
    t_button_outside();
    t_restore_expired();
    t_restore_blocked();
    t_goto_blocked();
    CHECK(wire_faults == 0, "lines rule held in every test: %u violation(s)", wire_faults);
    printf("session against the fake 135: %d checks, %d failure(s)\n", checks, fails);
    return fails ? 1 : 0;
}
