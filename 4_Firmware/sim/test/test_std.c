/* Tests of the firmware against the standard fake lens, the fake Tamron F051 (sim/lens_std.c, written from
 * 7_Docs/E-Mount/tamron.md), so that the board is tested against a lens other than the 135. Run by 4_Firmware/run.sh
 * (CI job `firmware`).
 * Argument: the findings list (sim/test/findings_std.txt, under the root that run.sh or mutants.sh gives).
 *
 * Everything is the real code: SESSION, TRANSACTION, bench_core, the journal and the HOST layer, on top of the
 * simulated PHY (sim/phy_sim.c) and of the fake F051 (sim/lens_std.c, unchanged), plugged in through the common
 * interface (sim/lens_sim.h, adapter sim/lens_sim_std.c). The program is linked with --wrap (sim/test/programs.sh):
 * bsk_phy_send and bsk_phy_poll go through the __wrap_ below, which record what the board sends and what it receives.
 *
 * Each expected value is written by hand, from the reference: "§ n" = section of 7_Docs/E-Mount/tamron.md,
 * "protocol.md § n" = section of 7_Docs/E-Mount/protocol.md. What the model fixes
 * without the reference saying it is an [ASSUMED] parameter of lens_std.h, named where an expected value depends on it.
 *
 * Discrepancies are not corrected here: a scenario whose expected value the firmware (or the model) does not meet stays
 * written as is, and it is entered in the findings list, sim/test/findings_std.txt, with its reason and its citation.
 * The program reads the list, prints it, then:
 *   - a failing scenario outside the list is a failure (exit 1);
 *   - a scenario of the list that passes is a failure: the finding is resolved, it must leave the list;
 *   - an entry that names no scenario, or without a reason or a citation, is a failure.
 * In a scenario of the list, a missed expected value is printed "mismatch", not "FAILURE": it is known. */
#define _POSIX_C_SOURCE 200809L   /* setitimer, the duration guard */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bsk_host.h"
#include "bsk_journal.h"
#include "bsk_session.h"
#include "lens_sim_std.h"
#include "phy_common.h"
#include "phy_sim.h"
#include "store_sim.h"
#include "jdecode.h"

#define MS 1000u
#define T0 (1000u * MS)

/* ─────────────────────────── checks, scenarios, findings ─────────────────────────── */

static int checks, fails;       /* outside the scenarios of the list */
static int sc_fails;            /* the current scenario */
static bool sc_listed;          /* the current scenario is a finding */
static bool quiet;              /* a start-up replayed to reach READY: its expected values are those of cold_start */

#ifndef GUARD_S
#define GUARD_S 20
#endif
#include "duration_guard.h"

#define CHECK(c, ...)                                                                   \
    do {                                                                                \
        checks++;                                                                       \
        if (!(c)) {                                                                     \
            sc_fails++;                                                                 \
            if (!quiet) printf("  %s %s:%d: ", sc_listed ? "mismatch" : "FAILURE", __FILE__, __LINE__); \
            if (!quiet) printf(__VA_ARGS__);                                            \
            if (!quiet) printf("\n");                                                   \
        }                                                                               \
    } while (0)

/* The findings list (sim/test/findings_std.txt). Block, separated by an empty line:
 *   @ <scenario>
 *   = <reason: what the firmware (or the model) does, against the expected value>   (one or more lines)
 *   § <citation>                                                                    (one or more lines)
 * Lines starting with # outside a block are comments. */
#define FINDING_CAP 32
static struct {
    char name[64];
    char why[2048];
    char quoted[1024];
    bool used;
} K[FINDING_CAP];
static size_t n_k;
static int list_faults;

static void cat(char *dst, size_t cap, const char *src)
{
    size_t n = strlen(dst);
    snprintf(dst + n, cap - n, "%s%s", n ? " " : "", src);
}

static void load_findings(const char *path)
{
    char line[1024];
    FILE *fp = fopen(path, "r");
    bool in = false;
    if (!fp) {
        printf("  FAILURE: findings list unreadable: %s\n", path);
        list_faults++;
        return;
    }
    while (fgets(line, sizeof line, fp)) {
        line[strcspn(line, "\n")] = 0;
        if (!line[0]) { in = false; continue; }
        if (line[0] == '#' && !in) continue;
        if (!strncmp(line, "@ ", 2)) {
            if (n_k == FINDING_CAP) { printf("  FAILURE: more than %d findings\n", FINDING_CAP); list_faults++; break; }
            memset(&K[n_k], 0, sizeof K[n_k]);
            if (strlen(line + 2) >= sizeof K[n_k].name) {   /* no scenario has such a long name */
                printf("  FAILURE: scenario name too long in the findings list: %s\n", line + 2);
                list_faults++;
            }
            memcpy(K[n_k].name, line + 2, strnlen(line + 2, sizeof K[n_k].name - 1));
            n_k++;
            in = true;
        } else if (in && !strncmp(line, "= ", 2)) {
            cat(K[n_k - 1].why, sizeof K[n_k - 1].why, line + 2);
        } else if (in && !strncmp(line, "§ ", strlen("§ "))) {
            cat(K[n_k - 1].quoted, sizeof K[n_k - 1].quoted, line + strlen("§ "));
        } else {
            printf("  FAILURE: unexpected line in the findings list: %s\n", line);
            list_faults++;
        }
    }
    fclose(fp);
    for (size_t i = 0; i < n_k; i++)
        if (!K[i].why[0] || !K[i].quoted[0]) {
            printf("  FAILURE: the finding '%s' has no reason or no citation\n", K[i].name);
            list_faults++;
        }
}

static long finding(const char *name)
{
    for (size_t i = 0; i < n_k; i++)
        if (!strcmp(K[i].name, name)) return (long)i;
    return -1;
}

/* ─────────────────────────── what the board does on the wire ─────────────────────────── */

typedef enum { A_SEND, A_RX, A_LENS_CS, A_ERR } act_kind_t;
typedef struct {
    act_kind_t  kind;
    uint64_t    t;
    bsk_frame_t frame;   /* A_SEND: sent; A_RX: received */
    bool        level;   /* A_LENS_CS */
} act_t;

#define LOG_CAP 60000u
static act_t LOG[LOG_CAP];
static size_t n_log;

static void note(act_t a)
{
    if (n_log < LOG_CAP) LOG[n_log] = a;
    n_log++;
}

bsk_err_t __real_bsk_phy_send(const bsk_frame_t *f);
bsk_err_t __wrap_bsk_phy_send(const bsk_frame_t *f);
bool __real_bsk_phy_poll(bsk_phy_event_t *ev);
bool __wrap_bsk_phy_poll(bsk_phy_event_t *ev);

/* The VD edges reported by the PHY, for the phase of the pair under LOG ALL (log_all_minute). */
static uint64_t VD_EDGES[8192];
static size_t n_vd;

bsk_err_t __wrap_bsk_phy_send(const bsk_frame_t *f)
{
    note((act_t){.kind = A_SEND, .t = phy_sim_now(), .frame = *f});
    return __real_bsk_phy_send(f);
}

bool __wrap_bsk_phy_poll(bsk_phy_event_t *ev)
{
    bool got = __real_bsk_phy_poll(ev);
    if (got && ev->kind == BSK_PHY_FRAME) note((act_t){.kind = A_RX, .t = ev->t_us, .frame = ev->u.frame});
    if (got && ev->kind == BSK_PHY_LENS_CS) note((act_t){.kind = A_LENS_CS, .t = ev->t_us, .level = ev->u.level});
    if (got && ev->kind == BSK_PHY_ERROR) note((act_t){.kind = A_ERR, .t = ev->t_us});
    if (got && ev->kind == BSK_PHY_VD && n_vd < sizeof VD_EDGES / sizeof VD_EDGES[0]) VD_EDGES[n_vd++] = ev->t_us;
    return got;
}

/* ─────────────────────────── a lost or wrong frame ─────────────────────────── */

/* The rules of the simulated PHY's hook (phy_sim_fault): the next `n` frames in direction
 * `to_lens` that carry a message of type `type` (the first one, the one following the 0x04, or an ack following the
 * 0x06) get the fate `fate`; `hit` counts them, `t_hit` records the instant of the last one. Forgotten at each
 * bench. */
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

static rule_t *lose(bool to_lens, uint8_t type, unsigned n, phy_sim_fate_t fate)
{
    RULES[n_rules] = (rule_t){.to_lens = to_lens, .type = type, .n = n, .fate = fate};
    phy_sim_fault(fault);
    return &RULES[n_rules++];
}

/* ─────────────────────────── the bench ─────────────────────────── */

static lstd_t L;
static lstd_params_t LP;
static bsk_session_params_t P;
static uint64_t d2_due;
static bool host_mode;          /* the HOST layer reads the acks (bsk_host_observe): the bench does not read them */

typedef struct { uint64_t t; uint8_t state; } chg_t;
static chg_t chg[512], mchg[512];
static size_t n_chg, n_mchg;
static uint8_t last_state, last_mv;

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

static void observe(void)
{
    bsk_ack_t a;
    bsk_status_t st = status();
    uint64_t t = phy_sim_now();
    if (host_mode) bsk_host_observe();               /* app_main: after each step */
    else
        while (bsk_session_ack(&a))
            if (n_acks < sizeof ACKS / sizeof ACKS[0]) ACKS[n_acks++] = (ack_rec_t){a, t};
    if (st.session_state != last_state && n_chg < sizeof chg / sizeof chg[0]) chg[n_chg++] = (chg_t){t, st.session_state};
    last_state = st.session_state;
    if (st.motion_state != last_mv && n_mchg < sizeof mchg / sizeof mchg[0]) mchg[n_mchg++] = (chg_t){t, st.motion_state};
    last_mv = st.motion_state;
}

static void run_to(uint64_t t_end)
{
    for (;;) {
        uint64_t t = phy_sim_next(), ts = bsk_session_next();
        if (ts < t) t = ts;
        if (d2_due > phy_sim_now() && d2_due < t) t = d2_due;   /* the debounce of D2 */
        if (t > t_end) t = t_end;
        phy_sim_run(t);
        bsk_session_step(t);
        observe();
        if (t >= t_end) break;
    }
}

static void run_for(uint64_t us) { run_to(phy_sim_now() + us); }

static void d2(bool present)
{
    phy_sim_d2(present);
    d2_due = phy_sim_now() + D2_DEBOUNCE_US;
}

/* The F051 powered off, default parameters (lstd_params_default); D2 absent, clock at 0; the session in OFF. */
static void bench(void)
{
    lstd_params_default(&LP);
    lstd_init(&L, &LP);
    phy_sim_init(lens_sim_std(&L), 0);
    bsk_session_params_default(&P);
    store_sim_reset();                               /* no mark stored */
    bsk_session_init(&P);
    bsk_journal_init(phy_sim_now);
    bsk_journal_set(false, false);
    bsk_host_init("1.3", "poweron", phy_sim_now);
    host_mode = false;
    n_rules = 0;                                     /* no frame lost */
    n_log = n_chg = n_mchg = n_acks = 0;
    n_vd = 0;
    d2_due = 0;
    last_state = SESSION_OFF;
    last_mv = MOTION_IDLE;
    run_to(T0);
}

/* The model parameters after bench(), before power-on: lstd_init again. */
static void params(void) { lstd_init(&L, &LP); }

/* The lens powered on (§ 2.1: init phase, free state) and its mount closed, at the current instant. */
static void mount_cold(void)
{
    lens_sim_power(lens_sim_std(&L), phy_sim_now(), true);
    d2(true);
}

static uint32_t cmd(bsk_cmd_op_t op, int32_t arg)
{
    bsk_cmd_t c = {.seq = ++seq_n, .op = op, .arg = arg};
    bsk_session_command(&c);
    observe();
    return c.seq;
}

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

/* `seq` received ACK_ACCEPTED then `r` with `why`, nothing else. */
static bool accepted_then(uint32_t seq, bsk_ack_result_t r, bsk_err_t why)
{
    const ack_rec_t *a = ack_of(seq, 0), *b = ack_of(seq, 1);
    return acks_of(seq) == 2 && a->a.result == ACK_ACCEPTED && b->a.result == r && b->a.reason == why;
}

static bool ever(uint8_t state)
{
    for (size_t i = 0; i < n_chg; i++)
        if (chg[i].state == state) return true;
    return false;
}

static bool motion_seen(size_t from, uint8_t st)
{
    for (size_t i = from; i < n_mchg; i++)
        if (mchg[i].state == st) return true;
    return false;
}

/* ── the wire log ── */

static const act_t *at(size_t i) { return i < n_log && i < LOG_CAP ? &LOG[i] : NULL; }

/* First entry from `from` on: frame sent (A_SEND) or received (A_RX) whose first message is `type`. */
static long find(size_t from, act_kind_t kind, uint8_t type)
{
    for (size_t i = from; at(i); i++)
        if (LOG[i].kind == kind && LOG[i].frame.msg[0] == type) return (long)i;
    return -1;
}

/* A frame received after entry `from` whose message is exactly `m`. */
static long find_rx_exact(size_t from, const uint8_t *m, size_t n)
{
    for (size_t i = from; at(i); i++)
        if (LOG[i].kind == A_RX && LOG[i].frame.len == n && !memcmp(LOG[i].frame.msg, m, n)) return (long)i;
    return -1;
}

static size_t count_rx(size_t from, uint8_t type)
{
    size_t n = 0;
    for (size_t i = from; at(i); i++) n += LOG[i].kind == A_RX && LOG[i].frame.msg[0] == type;
    return n;
}

/* A class 1 0x06 received after `from` followed, in its frame, by the sub-message `a b` (§ 2.5, § 4.4: the acks
 * are written at the write pointer of the 0x06, which starts at the end of the granted blocks: 40 bytes, type
 * included, for the layout that the board's 0x0A gives, blocks 1 to 6 of sizes 2, 11, 9, 4, 6, 7,
 * protocol.md § 7.6). */
#define LEN06 40u
static long find_ack(size_t from, uint8_t a, uint8_t b)
{
    for (size_t i = from; at(i); i++) {
        const bsk_frame_t *f = &LOG[i].frame;
        if (LOG[i].kind != A_RX || f->cls != 1 || f->msg[0] != 0x06) continue;
        for (size_t k = LEN06; k + 1 < f->len; k += 2)
            if (f->msg[k] == a && f->msg[k + 1] == b) return (long)i;
    }
    return -1;
}

/* The 0x03s sent since entry `from` all carry the aperture setpoint `code` at offsets 3-6, little-endian,
 * twice; at least one 0x03. */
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

static bool lens_clean(void) { return !lstd_out_of_model(&L) && !lstd_blocked(&L); }

/* ─────────────────────────── what the F051 replies (§ 1.2) ─────────────────────────── */

/* 0x01: 33 bytes, the type bitmap of § 1.2 (rule of protocol.md § 7.1) in these first nine, then zeros */
static const uint8_t R01_HEAD[] = {0x01, 0xFF, 0x9F, 0x78, 0x5D, 0x82, 0x60, 0x18, 0x5E};
/* 0x07: 35 bytes, "07 01 03 70 00 00 01 03 00 A0 34 C1 …" (§ 1.2; offsets 1-2, protocol.md § 7.7; the
 * unpublished bytes at zero) */
static const uint8_t R07_HEAD[] = {0x07, 0x01, 0x03, 0x70, 0x00, 0x00, 0x01, 0x03, 0x00, 0xA0, 0x34, 0xC1};
#define F051_NAME "E 24mm F2.8 F051"   /* 0x3F, 66 bytes, the name at offsets 1-64 (§ 1.1, § 1.2) */
#define F051_TYPE2 0xC134u             /* R07_HEAD, offsets 9-10 (bytes 10-11): what the board reads */
static const uint8_t R0B[] = {0x0B, 0x60, 0x00};   /* 0B <offset 0 of the request> 00 (§ 1.2) */
static const uint8_t R0D[] = {0x0D, 0x00};         /* § 1.2 */
static const uint8_t R10_OK[] = {0x10, 0x00};      /* § 3 */
static const uint8_t R10_FAIL[] = {0x10, 0x01};    /* an error flag of the focus or of the iris (§ 3) */
/* 0x0A: 0A + (request AND the capability mask FF FF 03 00 00 00 00 00 FF 00…, § 1.2); the request is the
 * board's, 0A FF 7F 00 00 00 00 00 00 3F 00… */
static const uint8_t R0A[] = {0x0A, 0xFF, 0x7F, 0, 0, 0, 0, 0, 0, 0x3F, 0, 0, 0, 0, 0, 0, 0};
/* The refusal (§ 2.3): 02 <received class> <type of the first sub-message, FF if it is the faulty one>
 * 04 00 00 00 00, in class 3 */
static const uint8_t REFUSED_P2[] = {0x02, 0x02, 0xFF, 0x04, 0, 0, 0, 0}; /* init message alone, outside init phase */

/* ─────────────────────────── the scenarios ─────────────────────────── */

/* The cold start up to READY, run for 10 s (the board's deadlines at most: init_home_ms 8 s). `tail`: the
 * fall of LENS_CS after the last byte (lens_cs_tail_us [ASSUMED]). */
static void cold(uint64_t tail)
{
    long i01, i10, r10, i0a, r0a, i;
    bsk_status_t st;
    bench();
    LP.lens_cs_tail_us = tail;
    params();
    mount_cold();
    run_for(10000 * MS);
    st = status();

    /* the F051's handshake (§ 2.8; lens_std.c, "Physical layer"): LENS_CS raised when
     * BODY_CS is high, lowered when it falls; the 0x01 after the fall (it proves the link) */
    i01 = find(0, A_SEND, 0x01);
    CHECK(i01 > 0 && LOG[0].kind == A_LENS_CS && LOG[0].level && LOG[1].kind == A_LENS_CS && !LOG[1].level &&
              LOG[1].t <= LOG[i01].t,
          "handshake: LENS_CS high then low before the 0x01");

    /* the init, each of its requests served in init phase, free state (§ 2.1, § 2.2), by its reply (§ 1.2) */
    i = find(i01 > 0 ? (size_t)i01 : 0, A_RX, 0x01);
    CHECK(i > 0 && LOG[i].frame.len == 33 && !memcmp(LOG[i].frame.msg, R01_HEAD, sizeof R01_HEAD) && LOG[i].frame.cls == 2,
          "0x01: 33 bytes, 01 FF 9F 78 5D 82 60 18 5E…, class 2");
    i = find(0, A_RX, 0x07);
    CHECK(i > 0 && LOG[i].frame.len == 35 && !memcmp(LOG[i].frame.msg, R07_HEAD, sizeof R07_HEAD), "0x07: 35 bytes, 07 01 03 70…");
    i = find(0, A_RX, 0x3F);
    CHECK(i > 0 && LOG[i].frame.len == 66 && !memcmp(LOG[i].frame.msg + 2, F051_NAME, strlen(F051_NAME)), "0x3F: 66 bytes, the name");
    i = find(0, A_RX, 0x08);
    CHECK(i > 0 && LOG[i].frame.len == 202, "0x08: 202 bytes");
    i = find(0, A_SEND, 0x08);
    CHECK(i > 0 && LOG[i].frame.len >= 2 && LOG[i].frame.msg[1] == 0x00,
          "0x08 sent: flags 00, the F051 is not a Samyang (06 for a Samyang only)");
    CHECK(find_rx_exact(0, R0B, sizeof R0B) > 0, "0x0B: 0B 60 00");
    i = find(0, A_RX, 0x09);
    CHECK(i > 0 && LOG[i].frame.len == 12, "0x09: 12 bytes");
    CHECK(find_rx_exact(0, R0D, sizeof R0D) > 0, "0x0D: 0D 00");

    /* homing: deferred reply 10 00 (§ 2.6, § 3); the 0x0A only after it (§ 2.6: a pending reply
     * gets the 0x0A refused); its reply, the granted mask (§ 1.2) */
    i10 = find(0, A_SEND, 0x10);
    r10 = find_rx_exact(0, R10_OK, sizeof R10_OK);
    i0a = find(0, A_SEND, 0x0A);
    r0a = find_rx_exact(0, R0A, sizeof R0A);
    CHECK(i10 > 0 && r10 > i10, "0x10 of the init, then 10 00");
    CHECK(i0a > r10 && r10 > 0, "the 0x0A after the 10 00, never before");
    CHECK(r0a > i0a && i0a > 0 && LOG[r0a].frame.cls == 2, "0x0A: 0A FF 7F 00 00 00 00 00 00 3F 00…, class 2");

    /* the flow: 0x05 and 0x06 in class 1 (§ 2.5) */
    i = find(r0a > 0 ? (size_t)r0a : 0, A_RX, 0x05);
    CHECK(i > 0 && LOG[i].frame.cls == 1, "the stream after the 0x0A: a class 1 0x05");
    i = find(r0a > 0 ? (size_t)r0a : 0, A_RX, 0x06);
    CHECK(i > 0 && LOG[i].frame.cls == 1 && LOG[i].frame.len >= LEN06, "the stream after the 0x0A: a class 1 0x06, 40 bytes at least");

    /* no refusal: each message is sent in the phase that accepts it (§ 2.2) */
    CHECK(count_rx(0, 0x02) == 0, "no 0x02 received (%zu)", count_rx(0, 0x02));
    CHECK(find(0, A_SEND, 0x40) < 0, "no 0x40 frame: the F051 is not a recognized Samyang");
    CHECK(ap03_all(0, 0x1312), "each 0x03 carries 12 13 12 13 at offsets 3-6: f/1.8 of each session (std.c:123, B2 11), "
          "brought back to the minimum of the F051's span, its reply to the 0x08, bytes 1-2, 12 13 (R08)");

    /* the board serves the lens: READY, the position published by the flow (0x06 block 2, bytes 0-1: the position
     * after homing, home_pos [ASSUMED] 16384), its name and its LensType2 */
    CHECK(st.session_state == SESSION_READY && st.position_valid, "READY, position valid (state %s)",
          bsk_state_name(st.session_state));
    CHECK(st.focus_position == 16384 && lstd_position(&L) == 16384, "position 16384 (%ld)", (long)st.focus_position);
    CHECK(!strcmp(st.lens_name, F051_NAME), "name '%s'", st.lens_name);
    CHECK(st.lens_id_product == F051_TYPE2, "LensType2 0x%04lX", (unsigned long)st.lens_id_product);
    CHECK(st.last_error == E_OK && !ever(SESSION_RECOVERING) && !ever(SESSION_FAULT), "neither resume nor FAULT");
    CHECK(L.phase == LSTD_FLOW, "the F051 streaming (%d)", L.phase);
    CHECK(lens_clean(), "the F051 stays within its model (%s)", L.oom_why ? L.oom_why : "blocked");
}

static void cold_start(void) { cold(0); }
static void cold_start_cs300(void) { cold(300); }

/* The fall of LENS_CS played at 0 and at 300 µs after the last byte (lens_cs_tail_us [ASSUMED], lens_std.h): same
 * result — the same messages sent, in the same order; the same messages received, in the same order; the same
 * published states. The instants, however, differ: each reply goes out 300 µs later. */
#define CMP_CAP 4096u
typedef struct { size_t n; bsk_frame_t f[CMP_CAP]; } seq_t;
static seq_t SENT0, RECV0, SENT, RECV;
static chg_t CHG0[512];
static size_t n_chg0;

static void frames(act_kind_t kind, seq_t *q)
{
    q->n = 0;
    for (size_t i = 0; at(i); i++)
        if (LOG[i].kind == kind && q->n < CMP_CAP) q->f[q->n++] = LOG[i].frame;
}

/* The first index where the two sequences differ (message and length, neither class nor sequence), n if none. */
static size_t differ(const seq_t *a, const seq_t *b)
{
    size_t i;
    for (i = 0; i < a->n && i < b->n; i++)
        if (a->f[i].len != b->f[i].len || memcmp(a->f[i].msg, b->f[i].msg, a->f[i].len)) return i;
    return a->n == b->n ? a->n : i;
}

static void lens_cs_fall(void)
{
    size_t j, ds, dr;
    int keep = sc_fails;
    quiet = true;
    cold(0);
    frames(A_SEND, &SENT0);
    frames(A_RX, &RECV0);
    memcpy(CHG0, chg, sizeof chg);
    n_chg0 = n_chg;
    cold(300);
    quiet = false;
    sc_fails = keep;                                 /* the start-up's expected values are those of cold_start */
    frames(A_SEND, &SENT);
    frames(A_RX, &RECV);
    ds = differ(&SENT0, &SENT);
    dr = differ(&RECV0, &RECV);
    CHECK(ds == SENT0.n && ds == SENT.n, "frames sent: %zu at 0 µs, %zu at 300 µs, frame #%zu differs (0x%02X / 0x%02X)", SENT0.n,
          SENT.n, ds + 1, ds < SENT0.n ? SENT0.f[ds].msg[0] : 0, ds < SENT.n ? SENT.f[ds].msg[0] : 0);
    CHECK(dr == RECV0.n && dr == RECV.n, "frames received: %zu at 0 µs, %zu at 300 µs, frame #%zu differs (0x%02X / 0x%02X)", RECV0.n,
          RECV.n, dr + 1, dr < RECV0.n ? RECV0.f[dr].msg[0] : 0, dr < RECV.n ? RECV.f[dr].msg[0] : 0);
    for (j = 0; j < n_chg && j < n_chg0 && chg[j].state == CHG0[j].state; j++) {}
    CHECK(n_chg == n_chg0 && j == n_chg, "the published states: %zu at 0 µs, %zu at 300 µs", n_chg0, n_chg);
}

/* A cold start, then READY expected (the start-up's expected values are those of cold_start). */
static bool ready_cold(void)
{
    int keep = sc_fails;
    quiet = true;
    cold(0);
    quiet = false;
    sc_fails = keep;
    CHECK(status().session_state == SESSION_READY, "precondition: READY after the cold start (state %s)",
          bsk_state_name(status().session_state));
    return status().session_state == SESSION_READY;
}

/* The lens left powered (§ 8): in flow, with the layout of the 0x0A of the previous session (the
 * reply R0A, bytes 1 to 16), the modules in service and referenced, the position 16384 (initial_position [ASSUMED]). */
static void stays_powered(void)
{
    lens_sim_powered_t st = {.flow = true, .grant = R0A + 1};
    long i01, r;
    bsk_status_t s;
    bench();
    CHECK(lens_sim_start_powered(lens_sim_std(&L), phy_sim_now(), &st), "the adapter accepts the state left powered");
    d2(true);
    run_for(15000 * MS);
    s = status();
    /* the 0x01 requires init phase: 0x02 with code 4, in class 3 — the first 0x02 received after it, before the next
     * request; the flow continues (§ 8; § 2.3) */
    i01 = find(0, A_SEND, 0x01);
    r = i01 >= 0 ? find((size_t)i01, A_RX, 0x02) : -1;
    CHECK(r > i01 && LOG[r].frame.cls == 3 && LOG[r].frame.len == sizeof REFUSED_P2 &&
              !memcmp(LOG[r].frame.msg, REFUSED_P2, sizeof REFUSED_P2) && find((size_t)i01 + 1, A_SEND, 0x07) > r,
          "the 0x01 refused: 02 02 FF 04 00 00 00 00, class 3, before the next request");
    CHECK(i01 >= 0 && find((size_t)i01, A_RX, 0x05) > 0 && find((size_t)i01, A_RX, 0x06) > 0, "the stream after the 0x01");
    /* the board serves the lens: READY, the position the flow publishes, without FAULT, within 15 s */
    CHECK(s.session_state == SESSION_READY && s.position_valid, "READY, position valid (state %s)", bsk_state_name(s.session_state));
    CHECK(s.focus_position == 16384, "position 16384 (%ld)", (long)s.focus_position);
    CHECK(!ever(SESSION_FAULT), "never FAULT");
    CHECK(lens_clean(), "the F051 stays within its model (%s)", L.oom_why ? L.oom_why : "blocked");
}

/* The lens left powered (§ 8), the return path (§ 8; components/session/init.c, INIT0A): its 0x01s refused
 * in flow (0x02, which TRANSACTION does not recognise as the reply: three deadlines of 300 ms), the soft reset — a
 * 0x0A, accepted in free state in any phase, which moves the flow to init phase and stops the flow (§ 2.4);
 * its reply, 0A + the granted mask (R0A, § 1.2) —, then the whole init in init phase: the 0x01 served (33 bytes), the
 * 10 00, the end-of-init 0x0A that brings the flow back, READY. The codes of the received 0x02s are not judged here
 * (stays_powered does it): they depend on the reception of a 0x01 right after the handshake, which the finding
 * stays_powered describes. */
static void stays_powered_reset(void)
{
    lens_sim_powered_t st = {.flow = true, .grant = R0A + 1};
    long i01, i0a, r0a, i01r, r01, j;
    size_t n01 = 0;
    bench();
    CHECK(lens_sim_start_powered(lens_sim_std(&L), phy_sim_now(), &st), "the adapter accepts the state left powered");
    d2(true);
    run_for(15000 * MS);
    i01 = find(0, A_SEND, 0x01);
    i0a = find(0, A_SEND, 0x0A);
    for (j = i01; j >= 0 && j < i0a; j = find((size_t)j + 1, A_SEND, 0x01)) n01++;
    CHECK(i01 >= 0 && i0a > i01 && n01 == 3 && LOG[i0a].t == LOG[i01].t + 900 * MS,
          "three 0x01 unanswered, then the soft reset's 0x0A at the deadline of the third (%zu)", n01);
    CHECK(i0a > 0 && LOG[i0a].frame.len == sizeof R0A && LOG[i0a].frame.msg[0] == 0x0A && LOG[i0a].frame.msg[1] == 0xFF &&
              LOG[i0a].frame.msg[2] == 0x7F && LOG[i0a].frame.msg[9] == 0x3F,
          "the soft reset's 0x0A: the init's, 0A FF 7F 00 00 00 00 00 00 3F 00…");
    r0a = i0a > 0 ? find_rx_exact((size_t)i0a, R0A, sizeof R0A) : -1;
    i01r = i0a > 0 ? find((size_t)i0a, A_SEND, 0x01) : -1;
    CHECK(r0a > i0a && i01r > r0a, "its reply, 0A + the granted mask, then the 0x01");
    r01 = i01r > 0 ? find((size_t)i01r, A_RX, 0x01) : -1;
    CHECK(r01 > i01r && LOG[r01].frame.len == 33 && !memcmp(LOG[r01].frame.msg, R01_HEAD, sizeof R01_HEAD),
          "the 0x01 served in init phase: 33 bytes, 01 FF 9F 78…");
    CHECK(r01 > 0 && find_rx_exact((size_t)r01, R10_OK, sizeof R10_OK) > 0 &&
              find((size_t)find_rx_exact((size_t)r01, R10_OK, sizeof R10_OK), A_SEND, 0x0A) > 0,
          "the whole init: 10 00, then the end-of-init 0x0A");
    CHECK(status().session_state == SESSION_READY && status().position_valid && status().focus_position == 16384,
          "READY, the stream's position (state %s, %ld)", bsk_state_name(status().session_state), (long)status().focus_position);
    CHECK(!ever(SESSION_RECOVERING) && !ever(SESSION_FAULT) && L.phase == LSTD_FLOW, "neither failure counted nor FAULT; the F051 streaming");
    CHECK(lens_clean(), "the F051 stays within its model (%s)", L.oom_why ? L.oom_why : "blocked");
}

/* goto by 0x1D up to ARRIVED (§ 2.2: 0x1D, in flow; § 4.4: 1D 00 in the flow, after the 0x06). */
static void goto_1d(void)
{
    uint32_t g;
    size_t from, m0;
    long a;
    if (!ready_cold()) return;
    from = n_log;
    m0 = n_mchg;
    g = cmd(CMD_FOCUS_GOTO, 20000);
    run_for(3000 * MS);
    a = find_ack(from, 0x1D, 0x00);
    CHECK(find(from, A_SEND, 0x04) >= 0, "the setpoint goes out with the loop");
    CHECK(a > 0, "1D 00 received after the 0x06, in the same class 1 frame");
    CHECK(count_rx(from, 0x02) == 0, "no 0x02: the 0x1D is accepted while streaming");
    CHECK(accepted_then(g, ACK_COMPLETED, E_OK), "ACK_ACCEPTED then ACK_COMPLETED");
    CHECK(motion_seen(m0, MOTION_MOVING) && status().motion_state == MOTION_ARRIVED, "MOVING then ARRIVED (%u)",
          status().motion_state);
    CHECK(status().focus_position == 20000 && lstd_position(&L) == 20000, "position 20000 (%ld, lens %ld)",
          (long)status().focus_position, (long)lstd_position(&L));
    CHECK(lens_clean(), "the F051 stays within its model (%s)", L.oom_why ? L.oom_why : "blocked");
}

/* goto beyond an end stop (§ 4.3). The bounds: the software limits that the F051 publishes in its 0x06, offsets
 * 7-10 (§ 2.5, § 4.3; soft_low 16384, soft_high 22743 [ASSUMED]), tightened by 5 steps by the board (PROTOCOL.md
 * § 2, line `r`): 16389 / 22738; the board refuses a target outside them before transmission, E_LIMIT, the published
 * bound included, and accepts the tightened bound: the work finishes there with 1D 00. Hard end stop: a lens in the
 * hard end stop zone (≥ hard_high 24216 [I]) finishes a 0x1D at the first check, without moving, whatever the
 * direction, with 1D 00; it does not leave it (§ 4.3). The zone is reached by a homing that leaves the focus there
 * (home_pos [ASSUMED] 24300), since no target can lead there (bounds). */
static void goto_endstop(void)
{
    uint32_t g;
    size_t from;
    if (!ready_cold()) return;
    CHECK(status().focus_min == 16389 && status().focus_max == 22738, "limits from the 0x06, ± 5 steps: 16389 / 22738 (%ld / %ld)",
          (long)status().focus_min, (long)status().focus_max);
    from = n_log;
    g = cmd(CMD_FOCUS_GOTO, 30000);
    run_for(500 * MS);
    CHECK(acks_of(g) == 1 && ack_of(g, 0)->a.result == ACK_REJECTED && ack_of(g, 0)->a.reason == E_LIMIT,
          "beyond the high limit: ACK_REJECTED, E_LIMIT");
    g = cmd(CMD_FOCUS_GOTO, 22743);
    CHECK(acks_of(g) == 1 && ack_of(g, 0)->a.result == ACK_REJECTED && ack_of(g, 0)->a.reason == E_LIMIT,
          "at the published high limit: ACK_REJECTED, E_LIMIT");
    CHECK(count_rx(from, 0x02) == 0 && lstd_position(&L) == 16384 && status().motion_state == MOTION_IDLE,
          "nothing sent to the lens, not moved");
    for (size_t i = from; at(i); i++)
        CHECK(!(LOG[i].kind == A_SEND && LOG[i].frame.msg[0] == 0x04 && LOG[i].frame.len > 14), "no 0x1D sent");
    from = n_log;
    g = cmd(CMD_FOCUS_GOTO, 22738);
    run_for(3000 * MS);
    CHECK(find_ack(from, 0x1D, 0x00) > 0, "at the limit: 1D 00 in the stream");
    CHECK(accepted_then(g, ACK_COMPLETED, E_OK) && status().motion_state == MOTION_ARRIVED, "at the limit: ARRIVED, ACK_COMPLETED");
    CHECK(status().focus_position == 22738 && lstd_position(&L) == 22738, "at the limit: stopped at 22738 (%ld)",
          (long)status().focus_position);

    bench();
    LP.home_pos = 24300;
    params();
    mount_cold();
    run_for(10000 * MS);
    CHECK(status().session_state == SESSION_READY && status().focus_position == 24300,
          "hard stop: READY at 24300 (state %s, %ld)", bsk_state_name(status().session_state), (long)status().focus_position);
    if (status().session_state != SESSION_READY) return;
    from = n_log;
    g = cmd(CMD_FOCUS_GOTO, 20000);
    run_for(3000 * MS);
    CHECK(find_ack(from, 0x1D, 0x00) > 0, "hard stop: 1D 00 in the stream");
    CHECK(lstd_position(&L) == 24300 && status().focus_position == 24300, "hard stop: not moved (%ld)", (long)lstd_position(&L));
    CHECK(accepted_then(g, ACK_COMPLETED, E_OK) && status().motion_state == MOTION_ARRIVED, "hard stop: ARRIVED, ACK_COMPLETED");
}

/* One minute of LOG ALL from the F051's power-on — its init, the layout of its 0x0A, three gotos; no
 * ring, which the fake F051 does not model —, drained every 20 ms like the board's task (the test decoder of
 * test_session135): each decoded frame of the journal is the next one of its direction on the wire, byte for byte;
 * nothing silenced or lost; the worst second below half the floor of the USB link, 64 000 bytes per second. */
typedef struct { size_t wi[2]; unsigned same, differ, diff_lines, x1d, ack06, x0a; } wire_cmp_t;

static void minute_frame(const jd_frame_t *d, void *ctx)
{
    wire_cmp_t *c = ctx;
    act_kind_t k = d->rx ? A_RX : A_SEND;
    size_t *i = &c->wi[d->rx];
    const bsk_frame_t *w;
    while (*i < n_log && *i < LOG_CAP && LOG[*i].kind != k) (*i)++;
    if (*i >= n_log || *i >= LOG_CAP) {
        c->differ++;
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
        c->ack06 += d->rx && w->msg[0] == 0x06 && w->len > LEN06;
        c->x0a += w->msg[0] == 0x0A;
    }
    (*i)++;
}

static void log_all_minute(void)
{
    static jd_meter_t m;
    wire_cmp_t c = {{0, 0}, 0, 0, 0, 0, 0, 0};
    uint64_t t0;
    uint32_t d0, worst_s;
    size_t wire = 0, pairs = 0, off_phase = 0;
    bench();
    jd_reset();
    memset(&m, 0, sizeof m);
    d0 = bsk_journal_dropped();
    bsk_journal_set(true, true);
    t0 = m.t0_us = phy_sim_now();
    mount_cold();
    for (uint64_t t = t0 + 20 * MS; t <= t0 + 60000 * MS; t += 20 * MS) {
        uint64_t el = t - t0;
        if (el == 15000 * MS) (void)cmd(CMD_FOCUS_GOTO, 20000);
        if (el == 25000 * MS) (void)cmd(CMD_FOCUS_GOTO, 17000);
        if (el == 40000 * MS) (void)cmd(CMD_FOCUS_GOTO, 21000);
        run_to(t);
        jd_drain(&m, t, minute_frame, &c);
    }
    for (size_t i = 0; i < n_log && i < LOG_CAP; i++) wire += LOG[i].kind == A_SEND || LOG[i].kind == A_RX;
    for (size_t v = 0, i = 0; v + 1 < n_vd; v++) {           /* the pair at VD + 8.6 / + 10.1 ms, held under LOG ALL */
        size_t n03 = 0, n04 = 0;
        bool at03 = false, at04 = false;
        if (VD_EDGES[v] < t0 + 15000 * MS) continue;           /* the loop started (the first goto at 15 s) */
        while (i < n_log && i < LOG_CAP && LOG[i].t < VD_EDGES[v]) i++;
        for (size_t k = i; k < n_log && k < LOG_CAP && LOG[k].t < VD_EDGES[v + 1]; k++) {
            if (LOG[k].kind != A_SEND) continue;
            if (LOG[k].frame.msg[0] == 0x03) n03++, at03 = LOG[k].t == VD_EDGES[v] + 8600;
            if (LOG[k].frame.msg[0] == 0x04) n04++, at04 = LOG[k].t == VD_EDGES[v] + 10100;
        }
        pairs++;
        off_phase += n03 != 1 || n04 != 1 || !at03 || !at04;
    }
    worst_s = jd_worst_second(&m, 60);
    printf("    %u frames in the log (%zu on the wire), %u as differences; %llu bytes/s on average, %lu at worst over one second; "
           "the ring buffer: %zu bytes at most at one flush (20 ms), %lu at most in 500 ms\n",
           m.frames, wire, c.diff_lines, (unsigned long long)(m.bytes / 60), (unsigned long)worst_s, m.ring_max,
           (unsigned long)jd_worst_window(&m, 25));
    CHECK(status().session_state == SESSION_READY && status().focus_position == 21000, "READY, the last goto arrived (%ld)",
          (long)status().focus_position);
    CHECK(c.same == wire && c.differ == 0 && m.unknown == 0 && m.bad == 0,
          "every wire frame in the log, in the order of its direction, rebuilt byte for byte (%u of %zu)", c.same, wire);
    CHECK(bsk_journal_dropped() == d0 && m.lost == 0 && m.rxflood == 0, "nothing muted or lost: dropped %lu, lost %u, rxflood %u",
          (unsigned long)(bsk_journal_dropped() - d0), m.lost, m.rxflood);
    CHECK(c.x0a >= 2 && c.x1d >= 3 && c.ack06 >= 3 && c.diff_lines * 10 > wire * 9,
          "the stream covered: the 0x0A and its reply (%u), the 0x04 + 0x1D (%u), the 0x06 acked (%u), nine frames out of ten as "
          "differences (%u)", c.x0a, c.x1d, c.ack06, c.diff_lines);
    CHECK(worst_s * 2 < 64000u && m.ring_max < 8192, "the worst second (%lu) under 32 000 bytes, the ring buffer (%zu) under 8 KB",
          (unsigned long)worst_s, m.ring_max);
    CHECK(pairs >= 2600 && off_phase == 0, "the pair at VD + 8.6 / + 10.1 ms under LOG ALL: %zu edges, %zu off phase", pairs,
          off_phase);
    CHECK(lens_clean(), "the F051 stays within its model (%s)", L.oom_why ? L.oom_why : "blocked");
    bsk_journal_set(false, false);
}

/* q during a goto: 0x1C, "stop" work (§ 4.5); 1C 01 in the flow (§ 4.4); the 0x1D overwritten
 * by the 0x1C has no ack (§ 4.4, eviction); the board: ABORTED. The motor at 5000 steps/s
 * (steps_per_s [ASSUMED]): the goto from 16384 to 22000 lasts more than one second. */
static void q_1c(void)
{
    uint32_t g, q;
    size_t m0, fq;
    int32_t p;
    bench();
    LP.steps_per_s = 5000;
    params();
    mount_cold();
    run_for(10000 * MS);
    CHECK(status().session_state == SESSION_READY, "precondition: READY (state %s)", bsk_state_name(status().session_state));
    if (status().session_state != SESSION_READY) return;
    m0 = n_mchg;
    g = cmd(CMD_FOCUS_GOTO, 22000);
    run_for(300 * MS);
    fq = n_log;
    q = cmd(CMD_FOCUS_STOP, 0);
    run_for(1000 * MS);
    p = lstd_position(&L);
    CHECK(find(fq, A_SEND, 0x1C) >= 0 && LOG[find(fq, A_SEND, 0x1C)].frame.cls == 1, "0x1C sent, class 1");
    CHECK(find_ack(fq, 0x1C, 0x01) > 0, "1C 01 in the stream, after the 0x06");
    CHECK(find_ack(fq, 0x1D, 0x00) < 0 && find_ack(fq, 0x1D, 0x01) < 0, "no 1D ack after the 0x1C");
    CHECK(accepted_then(q, ACK_COMPLETED, E_OK), "q: ACK_ACCEPTED then ACK_COMPLETED");
    CHECK(accepted_then(g, ACK_FAILED, E_ABORTED), "the goto: ACK_FAILED, E_ABORTED");
    CHECK(motion_seen(m0, MOTION_MOVING) && status().motion_state == MOTION_ABORTED, "MOVING then ABORTED (%u)",
          status().motion_state);
    CHECK(p > 16384 && p < 22000, "stopped on the way (%ld)", (long)p);
    run_for(500 * MS);
    CHECK(lstd_position(&L) == p && status().focus_position == p, "still, the position published (%ld)", (long)status().focus_position);
}

/* The init's homing replies 10 01 (homing_fails [ASSUMED]: an error flag of the modules, § 3): FAULT,
 * E_HOME_FAILED, terminal, no retry (INIT_HOME_FAILED, components/session/init.h); no 0x0A after. */
static void homing_10_01(void)
{
    long r;
    bench();
    LP.homing_fails = true;
    params();
    mount_cold();
    run_for(40000 * MS);
    r = find_rx_exact(0, R10_FAIL, sizeof R10_FAIL);
    CHECK(r > 0, "10 01 received");
    CHECK(status().session_state == SESSION_FAULT && status().last_error == E_HOME_FAILED, "FAULT, E_HOME_FAILED (%s, %s)",
          bsk_state_name(status().session_state), bsk_err_token(status().last_error));
    CHECK(r > 0 && find((size_t)r, A_SEND, 0x0A) < 0 && find((size_t)r, A_SEND, 0x01) < 0, "neither 0x0A nor a new attempt after");
    CHECK(!ever(SESSION_RECOVERING) && !ever(SESSION_READY), "neither resume nor READY");
}

/* The HOST layer end to end, like test_host135: v, t, r, f<n>, e, f, q. The replies are those of
 * PROTOCOL.md as the HOST layer writes them (components/host/host.c); the values, those of the F051: its name
 * (§ 1.1, 0x3F), its position (16384, home_pos [ASSUMED]), its bounds (0x06, offsets 7-10, goto_endstop above), its
 * aperture range, reply to the 0x08, bytes 1-4, 12 13 / 00 19 (§ 1.2): f/2.9 and f/22.6, i.e. 2.8-22 in the
 * usual third stops; after a5.6, the 0x03 carries the code of f/5.6, 0x14F9, computed by hand
 * (round(256 × (2·log2(5.6) + 16)) = 5369). */
static char R[BSK_HOST_REPLY_MAX];

static const char *ask(const char *line)
{
    if (!bsk_host_line(line, R, sizeof R)) R[0] = 0;
    return R;
}

#define ASK(line, want) CHECK(!strcmp(ask(line), want), "'%s' -> '%s', expected '%s'", line, R, want)
#define T_HAS(kv) CHECK(strstr(ask("t"), kv) != NULL, "t carries %s: '%s'", kv, R)
/* move_rc, a field of `DEBUG`: " move_rc=<v>", followed by a space or the end of the line. */
static bool has_field(const char *line, const char *kv)
{
    const char *p = strstr(line, kv);
    return p && (p[strlen(kv)] == ' ' || p[strlen(kv)] == '\0');
}
#define MOVE_RC(v) CHECK(has_field(ask("DEBUG"), " move_rc=" v), "DEBUG carries move_rc=%s: '%s'", v, R)

static void host_layer(void)
{
    size_t from;
    bench();
    host_mode = true;
    LP.steps_per_s = 5000;                           /* q during the second goto: more than one second of motion */
    params();
    ASK("v", "1.3");
    T_HAS(" present=0 ");
    ASK("f", "nc");
    mount_cold();
    run_for(10000 * MS);
    ASK("v", "1.3");
    T_HAS(" present=1 ");
    T_HAS(" boot_state=ready ");
    T_HAS(" last_op=boot:ok ");
    ASK("i", F051_NAME);
    ASK("r", "16389-22738");                         /* 5 steps inside the published bounds */
    ASK("a", "2.8-22");
    from = n_log;
    ASK("a5.6", "ok");
    run_for(100 * MS);
    CHECK(ap03_all(from, 0x14F9), "after a5.6: each 0x03 carries F9 14 F9 14");
    ASK("f30000", "er range limits");
    ASK("f", "16384");
    ASK("e", "n");
    ASK("f20000", "ok");
    ASK("e", "y");
    run_for(3000 * MS);
    ASK("e", "n");
    ASK("f", "20000");
    MOVE_RC("ok");
    ASK("f16500", "ok");
    run_for(300 * MS);
    ASK("q", "ok");
    run_for(1000 * MS);
    ASK("e", "n");
    MOVE_RC("aborted");
    CHECK(atoi(ask("f")) > 16500 && atoi(R) < 20000, "f: stopped on the way ('%s')", R);
}

/* The return to mark at start-up, against the F051. The mark's key, computed by hand: bytes 1-2 and 10-11
 * of the 0x07 (01 03, 34 C1: R07_HEAD), byte 1 of the reply to the 0x08 (12), then the nominal focal length
 * of the 0x05, offsets 26-27, which the model leaves at 0: (0 + 5) / 10 = 0, "000". The mark 20000, direction
 * unknown: arrival decreasing; the F051 finishes its init at 16384 (home_pos [ASSUMED]), below it: the direct path
 * would arrive increasing. The F051 is not the 135: X = 1 % of the travel of the 0x06, (22738 − 16389) / 100 = 63;
 * first 20063, then 20000. */
#define KEYF051 "010334c112000"

static void restoring_mark(void)
{
    uint16_t t[4] = {0};
    size_t n = 0;
    bench();
    store_sim_poke(KEYF051, 20000);
    mount_cold();
    run_for(15000 * MS);
    for (size_t i = 0; at(i); i++)
        if (LOG[i].kind == A_SEND && LOG[i].frame.msg[0] == 0x04 && LOG[i].frame.len == 19 && LOG[i].frame.msg[14] == 0x1D) {
            if (n < 4) t[n] = (uint16_t)(LOG[i].frame.msg[15] | LOG[i].frame.msg[16] << 8);
            n++;
        }
    CHECK(ever(SESSION_RESTORING) && n_chg >= 2 && chg[n_chg - 2].state == SESSION_RESTORING && chg[n_chg - 1].state == SESSION_READY,
          "RESTORING, then READY");
    CHECK(n == 2 && t[0] == 20063 && t[1] == 20000, "two 0x1D, 20063 then 20000: X = 63 (%zu: %u, %u)", n, t[0], t[1]);
    CHECK(status().session_state == SESSION_READY && status().focus_position == 20000 && lstd_position(&L) == 20000 &&
              status().mark_valid && status().mark_position == 20000,
          "READY on the mark, 20000 (%ld)", (long)status().focus_position);
    CHECK(g_store_sim.writes == 0 && n_acks == 0, "nothing written to the store (the mark is written only on a gesture), no ack");
    CHECK(count_rx(0, 0x02) == 0 && lens_clean(), "no 0x02; the F051 stays within its model (%s)", L.oom_why ? L.oom_why : "blocked");
}

/* The transitions out of the journal since the last call, without their instant ("* session powering"), in a row;
 * the other lines counted by their start. */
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

/* The F051's start-up under LOG ON, under a heavier load than the real board's in its first second: no transition may
 * be muted by the load lines that share the journal with it (the transitions have their own count, PROTOCOL.md § 3,
 * `LOG`); the hazard is a start-up whose `* session ready` is lost. The load: a FAULT edge of the motor rail every
 * 5 ms (`* rail`, under the cap, 200 per second; the journal only) and, once the insertion is confirmed, an XDETECT
 * bounce every 100 ms (`* xdetect <t> bounce`, under the cap; nothing cut). The mark 20000
 * stored, direction unknown: RESTORING via the overshoot, 20063 then 20000 (restoration); the F051's 1D 00 comes at
 * the end of the move (goto): COMMANDED, MOVING, SETTLING, ARRIVED, twice. Each transition of the start-up is in the
 * journal, in order, written by hand; the load lines stay capped. */
static void loaded_start(void)
{
    static const char *const want[] = {
        "* session powering", "* session identifying", "* session restoring",
        "* restore mark=20000 dir=unknown x=63 path=overshoot via=20063",
        "* motion commanded", "* motion moving", "* motion settling", "* motion arrived",
        "* motion commanded", "* motion moving", "* motion settling", "* motion arrived",
        "* session ready", "* restore end=arrived",
    };
    const size_t n_want = sizeof want / sizeof want[0];
    uint64_t t0, tr = 0;
    unsigned edges = 0, bounces = 0, lost = 0;
    uint32_t d0;
    bool active = false;
    bench();
    store_sim_poke(KEYF051, 20000);
    bsk_journal_set(true, false);
    tr_take();
    n_tr = n_rail = n_bounce = 0;
    d0 = bsk_journal_dropped();
    t0 = phy_sim_now();
    mount_cold();
    for (unsigned i = 0; phy_sim_now() < t0 + 15000 * MS && (!tr || phy_sim_now() < tr + 1000 * MS); i++) {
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
    CHECK(status().focus_position == 20000 && lens_clean(), "READY on the mark, the F051 within its model (%s)",
          L.oom_why ? L.oom_why : "blocked");
    bsk_journal_set(false, false);
}

/* The F051's adapter to the common interface (sim/lens_sim_std.c): it refuses, without starting anything, what the
 * F051 cannot represent — service mode (no 0x40 channel, § 5.2: ≥ 0x40 refused), a flow without a layout, a
 * layout without a flow — and passes the layout as is. */
static void interface_std(void)
{
    static const uint8_t other[16] = {0xFF, 0x01, 0, 0, 0, 0, 0, 0, 0x01};   /* 0x05 blocks 1-8 and 9, 0x06 block 1 */
    lens_sim_powered_t svc = {.flow = true, .service = true, .grant = R0A + 1};
    lens_sim_powered_t no_grant = {.flow = true};
    lens_sim_powered_t no_flow = {.flow = false, .grant = R0A + 1};
    lens_sim_powered_t idle = {.flow = false};
    lens_sim_powered_t ok = {.flow = true, .grant = other};
    lens_sim_t l;
    bench();
    l = lens_sim_std(&L);
    CHECK(!lens_sim_start_powered(l, phy_sim_now(), &svc) && !L.powered, "service mode: refused, nothing started");
    CHECK(!lens_sim_start_powered(l, phy_sim_now(), &no_grant) && !L.powered, "stream without layout: refused");
    CHECK(!lens_sim_start_powered(l, phy_sim_now(), &no_flow) && !L.powered, "layout without stream: refused");
    CHECK(lens_sim_start_powered(l, phy_sim_now(), &idle) && L.powered && L.phase == LSTD_INIT, "without stream: init phase");
    bench();
    l = lens_sim_std(&L);
    CHECK(lens_sim_start_powered(l, phy_sim_now(), &ok) && L.powered && L.phase == LSTD_FLOW, "flow: in flow");
    /* the layout passed as is: 0x05 blocks 1 to 9 (8 1 8 3 10 28 2 6 1), 0x06 block 1 (2) */
    CHECK(L.end05 == 6 + 67 && L.end06 == 6 + 2, "the layout of `grant` (end 0x05 %u, 0x06 %u)", L.end05, L.end06);
    CHECK(lens_sim_byte_us(l) == LP.byte_us && lens_sim_lens_cs_tail_us(l) == LP.lens_cs_tail_us,
          "byte_us and lens_cs_tail_us: those of the model");
    CHECK(!strcmp(l.ops->name, "fake Tamron F051"), "name: %s", l.ops->name);

    /* the converted outputs: the handshake (LENS_CS high then low, lens_std.c "Physical layer"), then the
     * reply to the 0x01 (§ 1.2), byte by byte, F0 first and 55 last */
    {
        static const uint8_t m01[33] = {0x01, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x01};
        uint8_t b[64];
        size_t n = fr_encode(2, 0, m01, sizeof m01, b), cs = 0, bytes = 0;
        uint64_t t;
        lens_sim_out_t o;
        uint8_t first = 0, last = 0;
        bool order = true;
        bench();
        l = lens_sim_std(&L);
        t = phy_sim_now();
        lens_sim_power(l, t, true);
        t += LP.boot_us + 1000;
        lens_sim_body_cs(l, t, true);
        t += LP.hs_us + 1000;
        lens_sim_body_cs(l, t, false);
        t += 1000;
        lens_sim_body_cs(l, t, true);
        for (size_t i = 0; i < n; i++) lens_sim_byte(l, t += LP.byte_us, b[i]);
        lens_sim_body_cs(l, t += 40, false);
        lens_sim_advance(l, t + 10000);
        while (lens_sim_out(l, &o)) {
            if (o.kind == LENS_SIM_LENS_CS) order = order && o.v == (cs++ % 2 == 0);
            else {
                if (!bytes++) first = o.v;
                last = o.v;
            }
        }
        CHECK(cs == 4 && order, "LENS_CS: high, low, high, low (%zu changes)", cs);
        CHECK(bytes == 41 && first == 0xF0 && last == 0x55, "the reply to the 0x01: 41 bytes, F0 … 55 (%zu, %02X … %02X)", bytes,
              first, last);
    }
}

/* ─────────────────────────── the init's resends ─────────────────────────── */

/* The entry of the k-th frame sent (A_SEND) or received (A_RX) of type `type`, -1 otherwise. */
static long nth(act_kind_t kind, uint8_t type, unsigned k)
{
    long i = find(0, kind, type);
    while (i >= 0 && k--) i = find((size_t)i + 1, kind, type);
    return i;
}

static unsigned n_sent(uint8_t type)
{
    unsigned n = 0;
    while (nth(A_SEND, type, n) >= 0) n++;
    return n;
}

/* The sends of `type`: exactly `n`, the same message, the k-th at t0 + dt[k] (µs). */
static bool sends_at(uint8_t type, unsigned n, const uint64_t *dt)
{
    long a = nth(A_SEND, type, 0);
    bool ok = a >= 0 && n_sent(type) == n;
    for (unsigned k = 1; ok && k < n; k++) {
        long b = nth(A_SEND, type, k);
        ok = LOG[b].frame.len == LOG[a].frame.len && !memcmp(LOG[b].frame.msg, LOG[a].frame.msg, LOG[a].frame.len) &&
             LOG[b].t == LOG[a].t + dt[k];
    }
    if (!ok) {
        printf("  0x%02X sent %u times:", type, n_sent(type));
        for (unsigned k = 0; nth(A_SEND, type, k) >= 0; k++)
            printf(" +%llu µs", (unsigned long long)(LOG[nth(A_SEND, type, k)].t - LOG[a].t));
        printf("\n");
    }
    return ok;
}

/* The reply to the 0x07 lost, the one to the 0x0D received wrong: each resent at its deadline, as is, once; the init
 * completes. */
static void resend_init(void)
{
    static const uint8_t once[] = {0x01, 0x3F, 0x08, 0x0B, 0x09, 0x10, 0x0A};
    rule_t *r07, *r0d;
    long b;
    bsk_status_t st;
    bench();
    r07 = lose(false, 0x07, 1, PHY_SIM_LOSE);
    r0d = lose(false, 0x0D, 1, PHY_SIM_GARBLE);
    mount_cold();
    run_for(10000 * MS);
    st = status();
    CHECK(r07->hit == 1 && sends_at(0x07, 2, (const uint64_t[]){0, 300 * MS}),
          "0x07: its reply lost, the same 0x07 at its deadline (300 ms), once");
    b = nth(A_SEND, 0x0D, 1);
    CHECK(r0d->hit == 1 && b >= 0 && sends_at(0x0D, 2, (const uint64_t[]){0, 300 * MS}) && LOG[b].t > r0d->t_hit &&
              LOG[b].frame.len == 2 && LOG[b].frame.msg[1] == 0x00,
          "0x0D: its reply received wrong, the error costs only the frame: the same 0x0D at its deadline (300 ms), once");
    for (size_t k = 0; k < sizeof once; k++) CHECK(n_sent(once[k]) == 1, "0x%02X sent once", once[k]);
    CHECK(st.session_state == SESSION_READY && !ever(SESSION_RECOVERING) && st.lens_id_product == F051_TYPE2 &&
              !strcmp(st.lens_name, F051_NAME) && (st.capabilities & CAP_APERTURE),
          "READY without resume: the identity, the name and the aperture range published");
    CHECK(count_rx(0, 0x02) == 0 && lens_clean(), "no refusal: the 0x07 and the 0x0D received twice are accepted (§ 2.2)");
}

/* Three replies to the 0x09 lost: three sends, then the loop at the third one's deadline (init_end), without 0x0D
 * or 0x0A. */
static void resend_init_3(void)
{
    rule_t *r;
    long c;
    bench();
    r = lose(false, 0x09, 3, PHY_SIM_LOSE);
    mount_cold();
    run_for(1500 * MS);
    c = nth(A_SEND, 0x09, 2);
    CHECK(r->hit == 3 && sends_at(0x09, 3, (const uint64_t[]){0, 300 * MS, 600 * MS}),
          "0x09 unanswered: three sends, each at the deadline of the previous one (300 ms)");
    CHECK(c >= 0 && n_sent(0x0D) == 0 && n_sent(0x10) == 0 && n_sent(0x0A) == 0 && find((size_t)c, A_SEND, 0x03) >= 0 &&
              LOG[find((size_t)c, A_SEND, 0x03)].t >= LOG[c].t + 300 * MS,
          "… then no more init request; the loop at the deadline of the third (init_end)");
}

/* The init's 0x0A and 0x10, their reply lost: never resent. Once the 0x0A is received, the F051 emits its flow
 * at each VD without waiting for the board's loop (§ 2.5); this 0x05, received before the board starts its loop,
 * does not serve S_FIRST05: the driver's homing starts at the first 0x05 received after the start, in the VD period
 * (60 Hz) that follows the 0x0A's deadline. */
static void resend_never(void)
{
    rule_t *r;
    long i, i1c, i05;
    uint64_t tl;
    bench();
    r = lose(false, 0x0A, 1, PHY_SIM_LOSE);
    mount_cold();
    run_for(10000 * MS);
    i = nth(A_SEND, 0x0A, 0);
    CHECK(r->hit == 1 && n_sent(0x0A) == 1, "0x0A: its reply lost, never resent (a toggle, § 2.4)");
    tl = i >= 0 ? LOG[i].t + 400 * MS : 0;          /* its deadline: init_end, the loop started */
    for (i05 = i >= 0 ? find((size_t)i, A_RX, 0x05) : -1; i05 >= 0 && LOG[i05].t < tl; i05 = find((size_t)i05 + 1, A_RX, 0x05)) {}
    i1c = find(0, A_SEND, 0x1C);
    CHECK(i >= 0 && find((size_t)i, A_RX, 0x05) >= 0 && LOG[find((size_t)i, A_RX, 0x05)].t < tl,
          "… the F051 streaming before the deadline of the 0x0A (its 0x0A received)");
    CHECK(i05 >= 0 && i1c >= 0 && LOG[i1c].t == LOG[i05].t && LOG[i05].t < tl + 16667 &&
              nth(A_SEND, 0x10, 1) >= 0 && LOG[nth(A_SEND, 0x10, 1)].frame.msg[1] == 0x08,
          "… init not done: at its deadline (400 ms), the loop; at the first 0x05 received after (%lld µs), the driver's homing, "
          "0x1C then 0x10 08", i05 >= 0 ? (long long)(LOG[i05].t - tl) : -1LL);

    bench();
    r = lose(false, 0x10, 1, PHY_SIM_LOSE);
    mount_cold();
    run_for(8500 * MS);
    i = nth(A_SEND, 0x10, 0);
    CHECK(r->hit == 1 && i >= 0 && LOG[i].frame.msg[1] == 0x1F && n_sent(0x10) == 1 && n_sent(0x0A) == 0,
          "0x10 1F: its reply lost, never resent; no 0x0A");
    CHECK(i >= 0 && find(0, A_SEND, 0x03) >= 0 && LOG[find(0, A_SEND, 0x03)].t >= LOG[i].t + 8000 * MS,
          "… the loop at its deadline, 8 s (init_end)");
}

/* ─────────────────────────── the goto's resend ─────────────────────────── */

/* The entry of the k-th 0x04 frame that carries a 0x1D, from entry `from` on; -1 otherwise. */
static long nth_1d(size_t from, unsigned k)
{
    for (size_t i = from; at(i); i++)
        if (LOG[i].kind == A_SEND && LOG[i].frame.msg[0] == 0x04 && LOG[i].frame.len == 19 && LOG[i].frame.msg[14] == 0x1D &&
            k-- == 0)
            return (long)i;
    return -1;
}

/* The 0x04 of the first pair sent at `t` or after, from entry `from` on; -1 otherwise. */
static long pair_at(size_t from, uint64_t t)
{
    for (size_t i = from; at(i); i++)
        if (LOG[i].kind == A_SEND && LOG[i].frame.msg[0] == 0x04 && LOG[i].t >= t) return (long)i;
    return -1;
}

/* The 0x1D lost towards the F051: the same one, at 1 s, then the arrival; three lost: STALLED at 3 s; a 0x1D received,
 * a target equal to the position included (the work finished at the first check, 1D 00, § 4.1): never resent. */
static void resend_goto(void)
{
    rule_t *r;
    size_t from;
    uint64_t t0;
    uint32_t g;
    long a, b;
    if (!ready_cold()) return;
    r = lose(true, 0x1D, 1, PHY_SIM_LOSE);
    from = n_log;
    t0 = phy_sim_now();
    g = cmd(CMD_FOCUS_GOTO, 20000);
    run_for(4000 * MS);
    a = nth_1d(from, 0);
    b = nth_1d(from, 1);
    CHECK(r->hit == 1 && a == pair_at(from, t0) && b >= 0 && b == pair_at(from, t0 + 1000 * MS) &&
              !memcmp(LOG[a].frame.msg + 14, LOG[b].frame.msg + 14, 5) && nth_1d(from, 2) < 0,
          "the 0x1D lost: the same, on the first pair after 1 s, once");
    CHECK(accepted_then(g, ACK_COMPLETED, E_OK) && status().focus_position == 20000 && lstd_position(&L) == 20000,
          "then the arrival, at 20000");

    from = n_log;
    g = cmd(CMD_FOCUS_GOTO, 20000);
    run_for(4000 * MS);
    CHECK(nth_1d(from, 0) >= 0 && nth_1d(from, 1) < 0 && accepted_then(g, ACK_COMPLETED, E_OK) && find_ack(from, 0x1D, 0x00) > 0,
          "the target equal to the position: a single 0x1D, 1D 00, ARRIVED");

    if (!ready_cold()) return;
    r = lose(true, 0x1D, 3, PHY_SIM_LOSE);
    from = n_log;
    t0 = phy_sim_now();
    g = cmd(CMD_FOCUS_GOTO, 20000);
    run_for(4000 * MS);
    CHECK(r->hit == 3 && nth_1d(from, 2) == pair_at(from, t0 + 2000 * MS) && nth_1d(from, 3) < 0,
          "three 0x1D lost: three sends, at 0, 1 and 2 s");
    CHECK(accepted_then(g, ACK_FAILED, E_STALL) && ack_of(g, 1)->t == t0 + 3000 * MS && lstd_position(&L) == 16384,
          "STALLED, E_STALL, at exactly 3 s; the F051 has not moved");
    CHECK(count_rx(0, 0x02) == 0 && lens_clean(), "no refusal, the F051 within its model");
}

/* ─────────────────────────── the stop watch ─────────────────────────── */

/* The journal: its lines since the last call, searched exactly. */
static bool jline(const char *line)
{
    char b[400];
    uint32_t g;
    size_t n;
    bool found = false;
    while ((n = bsk_journal_take(b, sizeof b - 1, &g)) > 0) {
        b[n] = 0;
        found = found || !strcmp(b, line);
    }
    if (!found) printf("  missing from the log: '%s'\n", line);
    return found;
}

static void jflush(void)
{
    char b[400];
    uint32_t g;
    while (bsk_journal_take(b, sizeof b, &g) > 0) {}
}

/* The entry of the k-th 0x1C sent from `from` on; -1 otherwise. */
static long nth_1c(size_t from, unsigned k)
{
    for (size_t i = from; at(i); i++)
        if (LOG[i].kind == A_SEND && LOG[i].frame.cls == 1 && LOG[i].frame.msg[0] == 0x1C && k-- == 0) return (long)i;
    return -1;
}

/* READY, the slow motor (steps_per_s [ASSUMED] at 1000 steps/s): a goto from 16384 to 22000 lasts 5.6 s, more than the
 * three 1.5 s windows of the stop; the journal on. */
static bool ready_slow(void)
{
    bench();
    LP.steps_per_s = 1000;
    params();
    mount_cold();
    run_for(10000 * MS);
    CHECK(status().session_state == SESSION_READY, "precondition: READY (state %s)", bsk_state_name(status().session_state));
    bsk_journal_set(true, false);
    jflush();
    return status().session_state == SESSION_READY;
}

/* q during a goto (from 16384 to 22000, moving for 300 ms): the 0x1C lost once, resent at 1.5 s, the stop;
 * lost three times: three sends, the give-up ("unconfirmed stop"); received: never resent, 1C 01 (§ 4.4). */
static void resend_stop(void)
{
    rule_t *r;
    size_t from;
    uint64_t tq;
    uint32_t q;
    long b;
    int32_t p;
    char l[80];
    if (!ready_slow()) return;
    (void)cmd(CMD_FOCUS_GOTO, 22000);
    run_for(300 * MS);
    r = lose(true, 0x1C, 1, PHY_SIM_LOSE);
    from = n_log;
    tq = phy_sim_now();
    q = cmd(CMD_FOCUS_STOP, 0);
    run_for(1400 * MS);
    CHECK(lstd_position(&L) > 16384 + 1500 && nth_1c(from, 1) < 0, "the 0x1C lost: the F051 still moving at 1.4 s, a single send");
    run_for(4600 * MS);
    p = lstd_position(&L);
    b = nth_1c(from, 1);
    CHECK(r->hit == 1 && nth_1c(from, 0) >= 0 && LOG[nth_1c(from, 0)].t == tq && b >= 0 && LOG[b].t == tq + 1500 * MS &&
              nth_1c(from, 2) < 0,
          "the same 0x1C at exactly 1.5 s, once");
    CHECK(b >= 0 && find_ack((size_t)b, 0x1C, 0x01) > 0 && p < 22000 && accepted_then(q, ACK_COMPLETED, E_OK),
          "then the stop: 1C 01, stopped on the way (%ld); q: ACK_COMPLETED", (long)p);
    snprintf(l, sizeof l, "* resend %llu msg=1C n=2 why=timeout", (unsigned long long)((tq + 1500 * MS) / 1000));
    CHECK(jline(l), "log: the resend of the 0x1C, at 1.5 s");

    if (!ready_slow()) return;
    (void)cmd(CMD_FOCUS_GOTO, 22000);
    run_for(300 * MS);
    r = lose(true, 0x1C, 3, PHY_SIM_LOSE);
    from = n_log;
    tq = phy_sim_now();
    (void)cmd(CMD_FOCUS_STOP, 0);
    run_for(6000 * MS);
    CHECK(r->hit == 3 && nth_1c(from, 1) >= 0 && LOG[nth_1c(from, 1)].t == tq + 1500 * MS && nth_1c(from, 2) >= 0 &&
              LOG[nth_1c(from, 2)].t == tq + 3000 * MS && nth_1c(from, 3) < 0,
          "three 0x1C lost: three sends, at 0, 1.5 and 3 s, not a fourth");
    CHECK(lstd_position(&L) == 22000, "never received: the F051 finishes its goto, 22000 (%ld)", (long)lstd_position(&L));
    snprintf(l, sizeof l, "* resend %llu msg=1C giveup why=timeout", (unsigned long long)((tq + 4500 * MS) / 1000));
    CHECK(jline(l), "log: the giving up, 'stop not confirmed', at 4.5 s");

    if (!ready_slow()) return;
    (void)cmd(CMD_FOCUS_GOTO, 22000);
    run_for(300 * MS);
    from = n_log;
    (void)cmd(CMD_FOCUS_STOP, 0);
    run_for(6000 * MS);
    CHECK(nth_1c(from, 0) >= 0 && nth_1c(from, 1) < 0 && find_ack(from, 0x1C, 0x01) > 0 && lstd_position(&L) < 22000,
          "the 0x1C received: 1C 01, never resent");
}

/* A goto admitted during the stop watch waits for its end (PROTOCOL.md § 2, `f<n>`): otherwise the lost 0x1C would
 * never be resent. The lost 0x1C is resent at 1.5 s, before the goto's 0x1D, which has not gone out; it is the one
 * that stops the F051 (1C 01), then the 0x1D goes out, and no 0x1C follows it. */
static void resend_stop_goto(void)
{
    rule_t *r;
    size_t from;
    uint32_t g;
    uint64_t tq;
    long b, a, d;
    if (!ready_slow()) return;
    (void)cmd(CMD_FOCUS_GOTO, 22000);
    run_for(300 * MS);
    r = lose(true, 0x1C, 1, PHY_SIM_LOSE);
    from = n_log;
    tq = phy_sim_now();
    (void)cmd(CMD_FOCUS_STOP, 0);
    run_for(500 * MS);
    g = cmd(CMD_FOCUS_GOTO, 22000);
    run_for(8000 * MS);
    b = nth_1c(from, 1);
    a = b >= 0 ? find_ack((size_t)b, 0x1C, 0x01) : -1;
    d = nth_1d(from, 0);
    CHECK(r->hit == 1 && b >= 0 && LOG[b].t == tq + 1500 * MS && a > b && d > a && nth_1c(from, 2) < 0,
          "the lost 0x1C resent at 1.5 s, before the 0x1D of the admitted goto; the stop acked (1C 01), then the 0x1D; no 0x1C"
          " after it");
    CHECK(accepted_then(g, ACK_COMPLETED, E_OK) && lstd_position(&L) == 22000, "the goto arrives, 22000 (%ld)", (long)lstd_position(&L));
}

/* q in RESTORING (the return to mark 20000, the slow motor): the 0x1C lost, resent at 1.5 s, in READY. */
static void resend_stop_restoring(void)
{
    rule_t *r;
    size_t from;
    uint64_t tq;
    uint32_t q;
    bench();
    LP.steps_per_s = 1000;
    params();
    store_sim_poke(KEYF051, 20000);
    mount_cold();
    while (!(status().session_state == SESSION_RESTORING && status().motion_state == MOTION_MOVING) &&
           phy_sim_now() < T0 + 15000 * MS)
        run_for(1 * MS);
    run_for(300 * MS);
    CHECK(status().session_state == SESSION_RESTORING, "precondition: RESTORING, moving");
    r = lose(true, 0x1C, 1, PHY_SIM_LOSE);
    from = n_log;
    tq = phy_sim_now();
    q = cmd(CMD_FOCUS_STOP, 0);
    run_for(5000 * MS);
    CHECK(accepted_then(q, ACK_COMPLETED, E_OK) && status().session_state == SESSION_READY, "q: READY");
    CHECK(r->hit == 1 && nth_1c(from, 1) >= 0 && LOG[nth_1c(from, 1)].t == tq + 1500 * MS && nth_1c(from, 2) < 0 &&
              find_ack((size_t)nth_1c(from, 1), 0x1C, 0x01) > 0 && lstd_position(&L) < 20063,
          "the 0x1C lost: the same at 1.5 s, once, 1C 01, stopped on the way (%ld)", (long)lstd_position(&L));
}


/* ─────────────────────────── loss, recovery, fault ─────────────────────────── */

/* The state changes published from instant `t` on: exactly `n`, in order. */
static bool states_from(uint64_t t, const uint8_t *st, size_t n)
{
    size_t k = 0;
    while (k < n_chg && chg[k].t < t) k++;
    if (n_chg - k != n) return false;
    for (size_t i = 0; i < n; i++)
        if (chg[k + i].state != st[i]) return false;
    return true;
}

/* A mute F051 (silent: the handshake remains, no frame): at each attempt, three 0x01 at 300 ms (init_ms), the soft
 * reset (the init's 0x0A, 400 ms, info_ms) without reply, three 0x01; the failure counted 3 x 300 + 400 + 3 x 300 =
 * 2200 ms after the first 0x01 (PROTOCOL.md § 7); RECOVERING, POWERING 3 s later; at the fourth failure, FAULT,
 * E_LOST: 24 0x01, 4 0x0A, nothing else from the init. */
static void mute_fault(void)
{
    static const uint8_t st[] = {SESSION_POWERING, SESSION_IDENTIFYING, SESSION_RECOVERING, SESSION_POWERING,
                                 SESSION_IDENTIFYING, SESSION_RECOVERING, SESSION_POWERING, SESSION_IDENTIFYING,
                                 SESSION_RECOVERING, SESSION_POWERING, SESSION_IDENTIFYING, SESSION_FAULT};
    long i01;
    size_t nr = 0;
    bench();
    L.f.silent = true;
    mount_cold();
    run_for(30000 * MS);
    i01 = find(0, A_SEND, 0x01);
    CHECK(states_from(0, st, sizeof st), "three times POWERING, IDENTIFYING, RECOVERING, then POWERING, IDENTIFYING, FAULT");
    CHECK(i01 >= 0 && n_chg > 2 && chg[2].state == SESSION_RECOVERING && chg[2].t == LOG[i01].t + 2200 * MS,
          "the first failure: 3 x 0x01, the 0x0A, 3 x 0x01: RECOVERING 2200 ms after the first 0x01");
    for (size_t k = 0; k + 1 < n_chg; k++)
        if (chg[k].state == SESSION_RECOVERING) {
            nr++;
            CHECK(chg[k + 1].state == SESSION_POWERING && chg[k + 1].t == chg[k].t + 3000 * MS, "resume %zu: POWERING 3 s after", nr);
        }
    CHECK(nr == 3 && status().session_state == SESSION_FAULT && status().last_error == E_LOST, "three resumes, FAULT, E_LOST");
    CHECK(n_sent(0x01) == 24 && n_sent(0x0A) == 4 && n_sent(0x07) == 0 && find(0, A_SEND, 0x03) < 0,
          "24 0x01, 4 0x0A (the soft reset of each attempt), neither 0x07 nor loop (%u, %u)", n_sent(0x01), n_sent(0x0A));
    CHECK(count_rx(0, 0x01) == 0 && L.phase == LSTD_INIT && !lstd_out_of_model(&L), "nothing received; the F051 in init phase, within its model");
}

/* The first 0x01 lost on the wire (the F051 does not receive it: mute for the board), the second answered: the same
 * 0x01 300 ms later (init_ms), the 0x07 at its reply; the whole init, without soft reset (a single 0x0A, the one at
 * the end of init), READY without recovery. */
static void mute_then_answer(void)
{
    rule_t *r;
    long a, b, rb, c07;
    bench();
    r = lose(true, 0x01, 1, PHY_SIM_LOSE);
    mount_cold();
    run_for(10000 * MS);
    a = nth(A_SEND, 0x01, 0);
    b = nth(A_SEND, 0x01, 1);
    rb = b >= 0 ? find((size_t)b, A_RX, 0x01) : -1;
    c07 = find(0, A_SEND, 0x07);
    CHECK(r->hit == 1 && sends_at(0x01, 2, (const uint64_t[]){0, 300 * MS}) && find(0, A_RX, 0x01) == rb,
          "the first 0x01 lost: the same 0x01 at its deadline (300 ms), the only one answered");
    CHECK(rb > b && LOG[rb].frame.len == 33 && !memcmp(LOG[rb].frame.msg, R01_HEAD, sizeof R01_HEAD) && c07 > rb &&
              LOG[c07].t == LOG[rb].t && a >= 0,
          "its reply, 33 bytes, 01 FF 9F 78…; the 0x07 at its reply");
    CHECK(n_sent(0x0A) == 1 && find_rx_exact(0, R10_OK, sizeof R10_OK) > 0 &&
              nth(A_SEND, 0x0A, 0) > find_rx_exact(0, R10_OK, sizeof R10_OK),
          "without soft reset: a single 0x0A, the end-of-init one, after the 10 00");
    CHECK(status().session_state == SESSION_READY && status().focus_position == 16384 && !ever(SESSION_RECOVERING) &&
              !ever(SESSION_FAULT),
          "READY at 16384, without resume (state %s)", bsk_state_name(status().session_state));
    CHECK(count_rx(0, 0x02) == 0 && lens_clean(), "no refusal; the F051 stays within its model (%s)", L.oom_why ? L.oom_why : "blocked");
}

static const struct {
    const char *name;
    const char *what;
    void (*fn)(void);
} SC[] = {
    {"interface_std", "the F051's adapter: what it refuses, what it lets through", interface_std},
    {"cold_start", "cold start: init phase, the init, 10 00, the 0x0A, the stream, READY (LENS_CS dropped at 0 µs)",
     cold_start},
    {"cold_start_cs300", "the same, LENS_CS dropped 300 µs after the last byte", cold_start_cs300},
    {"lens_cs_fall", "LENS_CS dropped at 0 and at 300 µs: the same frames, the same states", lens_cs_fall},
    {"stays_powered", "lens left powered, streaming (§ 8): the 0x01 refused, the stream, READY", stays_powered},
    {"stays_powered_reset", "lens left powered: 0x01 refused, soft reset (0x0A), the init in init phase, READY",
     stays_powered_reset},
    {"goto", "goto by 0x1D until ARRIVED, 1D 00 in the stream", goto_1d},
    {"goto_endstop", "goto beyond an end stop: refused outside the limits of the 0x06, accepted at the limit; the hard stop (§ 4.3)", goto_endstop},
    {"q", "q during a goto: 0x1C, 1C 01, ABORTED, no 1D ack", q_1c},
    {"homing_10_01", "the init homing replies 10 01: FAULT, E_HOME_FAILED (E3)", homing_10_01},
    {"host_layer", "the HOST layer end to end: v, t, r, f<n>, e, f, q", host_layer},
    {"resend_init", "the reply to the 0x07 lost, the one to the 0x0D wrong: resent, init complete, READY", resend_init},
    {"resend_init_3", "three replies to the 0x09 lost: three sends, then the loop without the rest of the init",
     resend_init_3},
    {"resend_never", "the 0x0A and the 0x10 of the init, their reply lost: never resent", resend_never},
    {"resend_goto", "the 0x1D lost: resent at 1 s, arrival; received: never; three lost: STALLED at 3 s",
     resend_goto},
    {"resend_stop", "q: the 0x1C lost, resent at 1.5 s; three lost, the giving up; received, never resent",
     resend_stop},
    {"resend_stop_goto", "a goto admitted while the stop is watched: the 0x1C resent before its 0x1D, none after", resend_stop_goto},
    {"resend_stop_restoring", "q in RESTORING, the 0x1C lost: resent at 1.5 s, in READY", resend_stop_restoring},
    {"restoring_mark", "RESTORING: the mark preloaded, 20063 then 20000 (X = 1 % drive travel), READY on it",
     restoring_mark},
    {"loaded_start", "the start under load (rail FAULT, XDETECT bounces), RESTORING: no transition muted",
     loaded_start},
    {"mute_fault", "a mute F051: 0x01, soft reset, 0x01, failure counted; FAULT, E_LOST at the fourth", mute_fault},
    {"mute_then_answer", "the first 0x01 lost, the second answered: the init without soft reset, READY", mute_then_answer},
    {"log_all_minute", "LOG ALL, one minute at 60 Hz: each frame in the log and rebuilt, nothing lost, the throughput",
     log_all_minute},
};
#define N_SC (sizeof SC / sizeof SC[0])

int main(int argc, char **argv)
{
    bool passed[N_SC];
    int wrong = 0;
    if (argc != 2) {
        fprintf(stderr, "usage: test_std <findings list (sim/test/findings_std.txt)>\n");
        return 2;
    }
    duration_guard_arm();
    load_findings(argv[1]);
    for (size_t i = 0; i < N_SC; i++) {
        long k = finding(SC[i].name);
        sc_listed = k >= 0;
        sc_fails = 0;
        printf("%s%s\n", SC[i].what, sc_listed ? " [finding]" : "");
        SC[i].fn();
        passed[i] = sc_fails == 0;
        if (k >= 0) K[k].used = true;
        if (!sc_listed) fails += sc_fails;
    }
    printf("findings (sim/test/findings_std.txt): %zu\n", n_k);
    for (size_t k = 0; k < n_k; k++) printf("  FINDING %s: %s (%s)\n", K[k].name, K[k].why, K[k].quoted);
    for (size_t i = 0; i < N_SC; i++) {
        long k = finding(SC[i].name);
        if (k >= 0 && passed[i]) {
            printf("  FAILURE: the finding '%s' is settled (the scenario passes): it must leave the list\n", SC[i].name);
            wrong++;
        }
    }
    for (size_t k = 0; k < n_k; k++)
        if (!K[k].used) {
            printf("  FAILURE: the finding '%s' names no scenario\n", K[k].name);
            wrong++;
        }
    printf("fake F051: %d checks, %d failure(s) outside findings, %zu scenario(s) as findings", checks, fails, n_k);
    printf(", %d list error(s)\n", wrong + list_faults);
    return fails || wrong || list_faults ? 1 : 0;
}
