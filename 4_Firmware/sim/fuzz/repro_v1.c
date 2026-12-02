/* The reproductions of C01 and C02 of 4_Firmware/verification/V1-defauts-contrats.md, against the fake 135 wrapped by
 * the rogue lens (rogue_lens.h), under the real SESSION, TRANSACTION, bench_core and HOST layer. Outside the suite and
 * the CI, like the rest of the bench (README.md): each judged scenario plays the defect the finding describes and
 * judges the property that defect breaks; all of them hold, and the suite replays the same scenarios
 * (test_session_script, test_host135). Built and run by repro_v1.sh, next to this file.
 *
 * What each scenario judges is a property written by hand, taken from the contract it cites:
 *
 *   c01-now, c01-held — PROTOCOL.md § 6: a request "ends with its response, with its deadline, or with its failed
 *     emission", and a failed emission after the frame was written may have left; bsk_session.h (bsk_session_command):
 *     an immediate send failure rejects Custom, a send that may have written (E_BUS_WRITTEN) loses the reply
 *     correlation (E_DESYNC). Property: a CUSTOM is never ended by the reply of an earlier CUSTOM. The fake 135 gives
 *     one reply per 0x40 request, in order (lens135.c, h40 and reply40_task: one buffer, one reply; two requests less
 *     than 50 ms apart give only one, hence the wait for the first reply to be sent before the second request): the
 *     k-th 0x40 frame received is the reply to the k-th request the lens received. B, the m-th request received, ended
 *     on receipt of the r-th reply, r < m: B took another one's reply. B refused (`er link desync`) or ended by its
 *     own: the property holds. The failure after the write is that of phy.c (bsk_phy_send) when uart_wait_tx_done fails
 *     after uart_write_bytes: the frame leaves, the lens receives it, then E_BUS_WRITTEN is returned, which tells it
 *     from a transmission that wrote nothing (bsk_phy.h); injected in the simulated PHY on the next 0x40 request
 *     (phy_sim_send_bus_written). The reply to A is delayed by the rogue lens (ROGUE_DELAY, 40 ms): the delay of a 0x40
 *     reply has no established bound (PROTOCOL.md § 6, cmd.c); the fake 135 alone always replies 50 ms later, before B
 *     leaves.
 *       - now: A requested outside the 0x03/0x04 pair, sent at once; the failure: refused (`er link bus`);
 *       - held: A requested between the 0x03 and the 0x04, held, sent after the 0x04; the failure: FAILED
 *         (`er link bus`).
 *     The side finding (c01-write, no verdict): a `CUSTOM WRITE 21` whose transmission fails after the write replies
 *     `er link bus`, and the fake 135 has stored 0x21 in its flash (PROTOCOL.md § 3.1: after an `er link bus` on
 *     CUSTOM WRITE, the value may have been stored).
 *
 *   c02-focal, c02-loss — PROTOCOL.md § 2, line `j`: "`js` and `jx` respond when the NVS write is finished, 2 s at
 *     most after the line"; bsk_session.h (bsk_session_command): mark commands complete on the storage result or the
 *     BSK_STORE_WRITE_MS deadline, even after leaving READY. Property: `js` gives
 *     a reply at most BSK_STORE_WRITE_MS (2 s) after its line, plus 100 ms (the steps). The store holds its operations
 *     (store_sim, hold) like its task on the board; the result of the `js` write is delivered (flush) just before the
 *     SESSION handles the 0x05 that carries the long release of the button, which the store task may do at any instant:
 *       - focal: that 0x05 carries a nominal focal length changed by 20 mm (the bsk_phy_poll wrapper changes it in the
 *         decoded frame): the mark key changes in the same 0x05;
 *       - loss: the 0x05 stream lost for 2.2 s (ROGUE_LOSS), the 0x06 alive: the key falls back to "" at expiry and
 *         returns on the first resumed 0x05, the one of the release; the real press lasts 1.5 s, long (the path of the
 *         135 alone, whose focal length does not change).
 *
 * The controls (c01-control, c02-control) run the same bench without the fault: A sent without error, `js` without the
 * button. A control shows that the bench plays its scenario, so that a judged scenario does not hold vacuously.
 *
 * Usage: repro_v1 [c01-control|c01-now|c01-held|c01-write|c02-control|c02-focal|c02-loss|all]. Output: one line per
 * fact, then `VERDICT <scenario> DEFECT …` or `VERDICT <scenario> HOLDS …` (`CONTROL <scenario> HOLDS|FALSE` for a
 * control); exit 1 if a judged scenario shows its defect, 2 if the bench could not run it or a control is false. */
#define _POSIX_C_SOURCE 200809L   /* setitimer, the duration guard */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bsk_host.h"
#include "bsk_journal.h"
#include "bsk_session.h"
#include "bsk_store.h"
#include "rogue_lens.h"
#include "lens_sim_135.h"
#include "phy_common.h"
#include "phy_sim.h"
#include "store_sim.h"

#define MS 1000u
#define S (1000u * MS)
#define T0 S
#define VD_US 16666u              /* the VD of the simulated PHY at 60 Hz, 1 000 000 / 60 */
#define GUARD_S 60
#define GUARD_EXIT 2              /* 1 is a scenario that shows its defect */
#include "test/duration_guard.h"

/* ─────────────────────────── the bench ─────────────────────────── */

static l135_t L;
static l135_params_t LP;
static rogue_t F;
static bsk_session_params_t P;
static uint64_t d2_due;

/* What the wrappers see. */
static unsigned n40_tx;           /* 0x40 requests passed to the simulated PHY (the lens receives them) */
static unsigned n40_rx;           /* 0x40 frames received by the board */
static uint64_t t40_tx[8], t40_rx[8];
static uint64_t last_vd;
static uint8_t  last_type;        /* the type of the last frame sent */
static uint64_t last_type_t;
static bool     flush_on05;       /* the next 0x05 read: the store delivers its held operations just before */
static bool     only_release;     /* ... only the one carrying the button released (offset 64 present, bit 3 at 0) */
static bool     focal_shift;      /* ... and its nominal focal length changed by 20 mm */
static uint64_t t_flush;

/* The SESSION acks, noted when posted (session_ack, cmd.c -> session.c), with n40_rx at that instant. */
typedef struct {
    uint32_t seq;
    int      r;
    int      why;
    uint64_t t;
    unsigned rx;
} ack_note_t;
static ack_note_t ACK[64];
static size_t n_ack;

bsk_err_t __real_bsk_phy_send(const bsk_frame_t *f);
bsk_err_t __wrap_bsk_phy_send(const bsk_frame_t *f);
bool __real_bsk_phy_poll(bsk_phy_event_t *ev);
bool __wrap_bsk_phy_poll(bsk_phy_event_t *ev);
void __real_session_ack(uint32_t seq, bsk_ack_result_t r, bsk_err_t why);
void __wrap_session_ack(uint32_t seq, bsk_ack_result_t r, bsk_err_t why);

bsk_err_t __wrap_bsk_phy_send(const bsk_frame_t *f)
{
    bsk_err_t e = __real_bsk_phy_send(f);
    last_type = f->msg[0];
    last_type_t = phy_sim_now();
    if (f->msg[0] != 0x40 || (e != E_OK && e != E_BUS_WRITTEN)) return e;
    if (n40_tx < 8) t40_tx[n40_tx] = phy_sim_now();
    n40_tx++;
    printf("t=%llu request 0x40 no. %u sent: 40 %02X %02X %02X%s\n", (unsigned long long)phy_sim_now(), n40_tx, f->msg[1],
           f->msg[2], f->msg[3],
           e == E_BUS_WRITTEN ? " — then E_BUS_WRITTEN returned (uart_wait_tx_done failing after the write)" : "");
    return e;
}

bool __wrap_bsk_phy_poll(bsk_phy_event_t *ev)
{
    bool got = __real_bsk_phy_poll(ev);
    if (!got) return false;
    if (ev->kind == BSK_PHY_VD) last_vd = ev->t_us;
    if (ev->kind != BSK_PHY_FRAME) return true;
    if (ev->u.frame.msg[0] == 0x40) {
        if (n40_rx < 8) t40_rx[n40_rx] = ev->t_us;
        n40_rx++;
        printf("t=%llu reply 0x40 no. %u received: 40 %02X %02X\n", (unsigned long long)ev->t_us, n40_rx, ev->u.frame.msg[1],
               ev->u.frame.msg[2]);
    }
    if (flush_on05 && ev->u.frame.msg[0] == 0x05 && ev->u.frame.len >= 29 &&
        (!only_release || (ev->u.frame.len > 65 && !(ev->u.frame.msg[65] & 0x08)))) {
        flush_on05 = false;
        t_flush = ev->t_us;
        if (focal_shift) {
            uint16_t fo = (uint16_t)(ev->u.frame.msg[27] | ev->u.frame.msg[28] << 8);
            uint16_t fn = (uint16_t)(fo + 200u);
            ev->u.frame.msg[27] = (uint8_t)fn;
            ev->u.frame.msg[28] = (uint8_t)(fn >> 8);
            printf("t=%llu this 0x05 (%u bytes, button %s) carries focal length %u instead of %u (tenths of mm)\n",
                   (unsigned long long)ev->t_us, ev->u.frame.len,
                   ev->u.frame.len > 65 ? (ev->u.frame.msg[65] & 0x08 ? "pressed" : "released") : "absent", fn, fo);
        }
        store_sim_flush();
        printf("t=%llu the store returns its held operations, just before this 0x05 (%u bytes, button %s)\n",
               (unsigned long long)ev->t_us, ev->u.frame.len,
               ev->u.frame.len > 65 ? (ev->u.frame.msg[65] & 0x08 ? "pressed" : "released") : "absent");
    }
    return true;
}

void __wrap_session_ack(uint32_t seq, bsk_ack_result_t r, bsk_err_t why)
{
    if (n_ack < sizeof ACK / sizeof ACK[0]) ACK[n_ack++] = (ack_note_t){seq, (int)r, (int)why, phy_sim_now(), n40_rx};
    __real_session_ack(seq, r, why);
}

/* ─────────────────────────── the app_main loop, the host line ─────────────────────────── */

static char R[BSK_HOST_REPLY_MAX];
static bool pending;              /* a deferred reply awaited (BSK_HOST_LATER) */
static const char *pending_line;
static uint64_t t_line;           /* the instant of the last line served */
static uint64_t t_reply;          /* the instant of its reply; 0 until it is given */
static char last_reply[BSK_HOST_REPLY_MAX];

static void reply_done(void)
{
    t_reply = phy_sim_now();
    snprintf(last_reply, sizeof last_reply, "%s", R);
    printf("t=%llu '%s' -> '%s' (%llu µs after the line)\n", (unsigned long long)t_reply, pending_line, R,
           (unsigned long long)(t_reply - t_line));
}

/* One SESSION step, then bsk_host_observe; the deferred reply asked again on every turn (host_usb.c). */
static void run_to(uint64_t t_end)
{
    for (;;) {
        uint64_t t = phy_sim_next(), ts = bsk_session_next();
        if (ts < t) t = ts;
        if (d2_due > phy_sim_now() && d2_due < t) t = d2_due;
        if (pending && phy_sim_now() + MS < t) t = phy_sim_now() + MS;   /* the board loop: one turn per ms */
        if (t > t_end) t = t_end;
        phy_sim_run(t);
        bsk_session_step(t);
        bsk_host_observe();
        if (pending && bsk_host_later(R, sizeof R) != BSK_HOST_LATER) {
            pending = false;
            reply_done();
        }
        if (t >= t_end) break;
    }
}

static void run_for(uint64_t us) { run_to(phy_sim_now() + us); }

/* One host line, between two steps, at the real instant of the turn (main.c). Returns the first seq posted during it. */
static uint32_t line(const char *l)
{
    const char *tail;
    size_t a0 = n_ack;
    bsk_session_real(phy_sim_now());
    t_line = phy_sim_now();
    t_reply = 0;
    pending_line = l;
    tail = bsk_host_line(l, R, sizeof R);
    if (tail == BSK_HOST_LATER) {
        pending = true;
        printf("t=%llu '%s': the reply waits (BSK_HOST_LATER)\n", (unsigned long long)t_line, l);
    } else {
        reply_done();
    }
    return n_ack > a0 ? ACK[a0].seq : 0;
}

static const ack_note_t *final_of(uint32_t seq)
{
    for (size_t i = 0; i < n_ack; i++)
        if (ACK[i].seq == seq && ACK[i].r != ACK_ACCEPTED) return &ACK[i];
    return NULL;
}

/* The fake 135 under the rogue lens, mounted, the session READY. */
static bool mounted(void)
{
    bsk_status_t st;
    l135_params_default(&LP);
    l135_init(&L, &LP);
    rogue_init(&F, lens_sim_135(&L));
    phy_sim_init(lens_sim_rogue(&F), 0);
    bsk_session_params_default(&P);
    store_sim_reset();
    bsk_session_init(&P);
    bsk_journal_init(phy_sim_now);
    bsk_journal_set(false, false);
    bsk_host_init("1.3", "poweron", phy_sim_now);
    flush_on05 = only_release = focal_shift = pending = false;
    n40_tx = n40_rx = 0;
    n_ack = 0;
    d2_due = 0;
    run_to(T0);
    l135_power(&L, phy_sim_now(), true);
    phy_sim_d2(true);
    d2_due = phy_sim_now() + D2_DEBOUNCE_US;
    run_for(4 * S);
    bsk_session_status(&st);
    printf("t=%llu the fake 135 mounted: %s\n", (unsigned long long)phy_sim_now(), bsk_state_name(st.session_state));
    return st.session_state == SESSION_READY;
}

/* Until `off` µs after the next VD edge. */
static void to_phase(uint32_t off)
{
    uint64_t v = last_vd;
    while (v + off <= phy_sim_now()) v += VD_US;
    run_to(v + off);
}

/* Until the fake 135 has sent the 0x40 reply it is preparing (reply40: 1, 2, 3, then 0). */
static bool lens_replied(void)
{
    bool seen = false;
    for (int i = 0; i < 1000; i++) {
        if (L.reply40) seen = true;
        else if (seen) return true;
        run_for(1 * MS);
    }
    return false;
}

/* ─────────────────────────── C01 ─────────────────────────── */

/* A then B, two `CUSTOM READ`; the transmission of A fails after the write (bus), requested between the 0x03 and the
 * 0x04 (held). Without bus, the control: A ended by its reply, B by its own. */
static int c01(const char *name, bool held, bool bus)
{
    uint32_t b;
    const ack_note_t *fb;
    printf("== %s: CUSTOM READ (A)%s, %s; then CUSTOM READ (B)\n", name,
           bus ? " whose send fails after the write" : ", sent without error (the control)",
           held ? "requested between the 0x03 and the 0x04 (held until the 0x04)" : "sent immediately");
    if (!mounted()) {
        printf("VERDICT %s NOT_RUN: the fake 135 is not READY\n", name);
        return 2;
    }
    rogue_rule(&F, (rogue_rule_t){.act = ROGUE_DELAY, .type = 0x40, .n = 1, .v = 40 * MS}); /* the reply to A, delayed */
    if (held) {
        to_phase(9300);           /* the 0x03 at VD + 8.6 ms, the 0x04 at VD + 10.1 ms (txn.c, PAIR03_US, PAIR04_US) */
        printf("t=%llu last frame sent: 0x%02X at t=%llu (the 0x04 follows at VD + 10.1 ms)\n",
               (unsigned long long)phy_sim_now(), last_type, (unsigned long long)last_type_t);
    } else {
        to_phase(12000);          /* after the 0x04, before the next 0x03 */
    }
    if (bus) phy_sim_send_bus_written(0x40);
    (void)line("CUSTOM READ");
    run_for(30 * MS);
    if (!bus) run_for(1500 * MS);   /* the control: A waits for its delayed reply */
    if (pending) {
        printf("VERDICT %s NOT_RUN: A did not finish\n", name);
        return 2;
    }
    if (bus && !lens_replied()) {
        printf("VERDICT %s NOT_RUN: the fake 135 did not reply to A\n", name);
        return 2;
    }
    if (bus)
        printf("t=%llu the fake 135 sent its reply to A; the rogue lens delays it by 40 ms\n",
               (unsigned long long)phy_sim_now());
    b = line("CUSTOM READ");
    run_for(1500 * MS);
    fb = final_of(b);
    printf("summary: %u 0x40 requests received by the lens, %u replies received by the board\n", n40_tx, n40_rx);
    if (!bus) {
        bool ok = fb && fb->r == ACK_COMPLETED && fb->rx == n40_tx;
        printf("CONTROL %s %s: B ended %s by reply no. %u, its own being no. %u\n", name, ok ? "HOLDS" : "FALSE",
               fb && fb->r == ACK_COMPLETED ? "ACK_COMPLETED" : "otherwise", fb ? fb->rx : 0, n40_tx);
        return ok ? 0 : 2;
    }
    if (!fb || fb->r == ACK_REJECTED || fb->r == ACK_FAILED) {
        printf("VERDICT %s HOLDS: B is ended by no reply ('%s')\n", name, last_reply);
        return 0;
    }
    if (fb->rx < n40_tx) {
        printf("VERDICT %s DEFECT: B, request no. %u received by the lens, ended ACK_COMPLETED on receipt of "
               "reply no. %u (that of A) at t=%llu, %llu µs after its send (the fake 135 replies 50 ms at the earliest); "
               "reply no. %u, its own, arrives at t=%llu with no requester\n",
               name, n40_tx, fb->rx, (unsigned long long)fb->t, (unsigned long long)(fb->t - t40_tx[n40_tx - 1]), n40_tx,
               (unsigned long long)(n40_rx >= n40_tx ? t40_rx[n40_tx - 1] : 0));
        return 1;
    }
    printf("VERDICT %s HOLDS: B ended by its own reply (no. %u)\n", name, fb->rx);
    return 0;
}

/* The side finding, no verdict: the flash written behind an `er link bus`. */
static int c01_write(void)
{
    printf("== c01-write: CUSTOM WRITE 21 whose send fails after the write (finding, without verdict)\n");
    if (!mounted()) return 2;
    to_phase(12000);
    printf("t=%llu the configuration of the fake 135: 0x%02X\n", (unsigned long long)phy_sim_now(), L.custom);
    phy_sim_send_bus_written(0x40);
    (void)line("CUSTOM WRITE 21");
    run_for(300 * MS);
    printf("t=%llu the configuration of the fake 135: 0x%02X; the reply to the line: '%s'\n",
           (unsigned long long)phy_sim_now(), L.custom, last_reply);
    printf("FINDING c01-write: %s\n", L.custom == 0x21 ? "the flash stored (0x21) behind 'er link bus'"
                                                            : "the flash not stored");
    return 0;
}

/* ─────────────────────────── C02 ─────────────────────────── */

/* `js`, its write held by the store; the button pressed before, released during the wait; the release read in a 0x05
 * that changes the focal length, or when the 0x05 stream returns after 2.2 s lost (loss). Without the button, the
 * control: the result delivered at the next 0x05, `js` answered. */
static int c02(const char *name, bool loss, bool button)
{
    uint64_t t_js, t_end;
    uint32_t sj;
    const ack_note_t *fj;
    printf("== %s: `js` waiting for its write, then %s\n", name,
           !button ? "its result returned at the next 0x05 (the control, without button)"
           : loss  ? "the long button release at the first 0x05 resumed after 2.2 s without 0x05"
                   : "the long button release in a 0x05 that changes the focal length");
    if (!mounted()) {
        printf("VERDICT %s NOT_RUN: the fake 135 is not READY\n", name);
        return 2;
    }
    L.in.button = button;
    if (button) printf("t=%llu the barrel button pressed\n", (unsigned long long)phy_sim_now());
    run_for(500 * MS);
    if (loss) {
        rogue_rule(&F, (rogue_rule_t){.act = ROGUE_LOSS, .type = 0x05, .n = 0, .v = 0});
        printf("t=%llu the 0x05 stream lost (the 0x06 continues)\n", (unsigned long long)phy_sim_now());
        run_for(500 * MS);
    }
    g_store_sim.hold = true;
    sj = line("js");
    t_js = t_line;
    if (!pending) {
        printf("VERDICT %s NOT_RUN: `js` does not wait for its write ('%s')\n", name, last_reply);
        return 2;
    }
    run_for(1000 * MS);
    if (button) {
        L.in.button = false;
        printf("t=%llu the barrel button released\n", (unsigned long long)phy_sim_now());
    }
    if (!button) {
        only_release = false;
    } else if (loss) {
        run_to(t_js + 1700 * MS);  /* past the 0x05 expiry (2 s, lost_ms), before the `js` deadline (2 s) */
        rogue_clear(&F);
        printf("t=%llu the 0x05 stream resumes\n", (unsigned long long)phy_sim_now());
        only_release = false;
    } else {
        only_release = true;
        focal_shift = true;
    }
    flush_on05 = true;
    run_for(1000 * MS);
    g_store_sim.hold = false;
    store_sim_flush();            /* the store released: what remains is delivered */
    t_end = t_js + 30 * S;
    run_to(t_end);
    fj = final_of(sj);
    printf("summary: %u writes (PUT, DEL) deposited to the store; the final ack of `js` (seq %lu): %s; `js` %s\n",
           g_store_sim.writes, (unsigned long)sj, fj ? (fj->r == ACK_COMPLETED ? "ACK_COMPLETED" : "ACK_FAILED") : "none",
           pending ? "still without reply" : "answered");
    if (!button) {
        bool ok = !pending && t_reply - t_js <= (uint64_t)BSK_STORE_WRITE_MS * MS + 100 * MS;
        printf("CONTROL %s %s: `js` answered '%s'\n", name, ok ? "HOLDS" : "FALSE", pending ? "" : last_reply);
        return ok ? 0 : 2;
    }
    if (pending) {
        printf("VERDICT %s DEFECT: `js` (t=%llu) without reply %llu s after its line (PROTOCOL.md § 2: 2 s at most); "
               "no other line is served during that time (bsk_host.h)\n",
               name, (unsigned long long)t_js, (unsigned long long)((t_end - t_js) / S));
        return 1;
    }
    if (t_reply - t_js > (uint64_t)BSK_STORE_WRITE_MS * MS + 100 * MS) {
        printf("VERDICT %s DEFECT: `js` answered %llu µs after its line (2 s at most)\n", name,
               (unsigned long long)(t_reply - t_js));
        return 1;
    }
    printf("VERDICT %s HOLDS: `js` answered '%s' %llu µs after its line\n", name, last_reply,
           (unsigned long long)(t_reply - t_js));
    return 0;
}

int main(int argc, char **argv)
{
    const char *w = argc > 1 ? argv[1] : "all";
    int r = 0, k;
    bool all = !strcmp(w, "all"), any = false;
    duration_guard_arm();
    setvbuf(stdout, NULL, _IOLBF, 0);
    if (argc > 2) {
        fprintf(stderr, "usage: repro_v1 [c01-control|c01-now|c01-held|c01-write|c02-control|c02-focal|c02-loss|all]\n");
        return 2;
    }
#define PLAY(label, call)                                                \
    if (all || !strcmp(w, label)) {                                       \
        any = true;                                                     \
        k = (call);                                                    \
        if (k > r) r = k;                                               \
    }
    PLAY("c01-control", c01("c01-control", false, false));
    PLAY("c01-now", c01("c01-now", false, true));
    PLAY("c01-held", c01("c01-held", true, true));
    PLAY("c01-write", c01_write());
    PLAY("c02-control", c02("c02-control", false, false));
    PLAY("c02-focal", c02("c02-focal", false, true));
    PLAY("c02-loss", c02("c02-loss", true, true));
    if (!any) {
        fprintf(stderr, "repro_v1: unknown scenario '%s'\n", w);
        return 2;
    }
    return r;
}
