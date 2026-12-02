/* The initialization sequence of IDENTIFYING: 0x01 (with its retries and one soft reset), 0x07,
 * 0x3F, 0x08, 0x0B, 0x09, 0x0D, 0x10 and 0x0A, the retry of idempotent requests, the recognition
 * of a Samyang that bench_core and TRANSACTION receive, and the start of cyclic traffic. The
 * supervisor (session.c) owns states and deadlines and acts on each init_reply result. */
#include "init.h"

#include <string.h>

#include "bsk_journal.h"
#include "bsk_txn.h"
#include "lens_rx.h"
#include "sends.h"

#define TRIES01        3      /* Total 0x01 attempts before soft reset, and again after it. */
#define LT2_135        8u     /* Samyang AF 135 LensType2 from its 0x07 identity. */

/* Initialization payloads derived from the NEX-7 exchange. */
static const uint8_t INIT01[] = {0x01, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x01,
                                 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
static const uint8_t INIT07[] = {0x07, 0x00};
static const uint8_t INIT3F[] = {0x3F, 0x00};
static const uint8_t INIT0B[] = {0x0B, 0x60, 0x00};
static const uint8_t INIT09[] = {0x09, 0x00, 0x00, 0x00, 0x00};
static const uint8_t INIT0D[] = {0x0D, 0x00};   /* 60 Hz selector. */
static const uint8_t INIT10[] = {0x10, 0x1F};   /* Home all supported groups. */
static const uint8_t INIT0A[] = {0x0A, 0xFF, 0x7F, 0, 0, 0, 0, 0, 0, 0x3F, 0, 0, 0, 0, 0, 0, 0};
/* Soft reset reuses INIT0A. The documented Tamron handler returns streaming mode to
 * initialization; the 135 stops motors, echoes and resumes the nonzero stream mask. This
 * difference is why 0x0A is not generally retried (7_Docs/E-Mount/tamron.md § 2.2, § 2.4;
 * 7_Docs/E-Mount/samyang.md § 2.3). */

typedef enum {
    S_Q01, S_Q07, S_Q3F, S_Q08, S_Q0B, S_Q09, S_Q0D, S_Q10, S_Q0A,
    S_RESET0A,
} q_t;

static struct {
    bsk_session_params_t p;
    uint64_t             now;
    q_t                  step;
    init_next_t          next;

    /* 0x01 attempts since the current initial or post-reset sequence began. */
    int                  tries01;
    /* Retain the exact payload and timeout for idempotent retries. */
    uint8_t              q[sizeof INIT01];
    uint16_t             q_len;
    uint32_t             q_ms;
    int                  sends;

    /* Per-session fields cleared or recomputed by init_forget after lens_rx_forget. */
    bool     reset_done;
    bool     init_done;
    bsk_bench_lens_t lens;            /* Declaration to bench_core; BSK_BENCH_OTHER: no recognized Samyang. */
} in;

/* ask copies each request into in.q for retries, then TRANSACTION copies it into a message
 * (bsk_txn.h, a precondition it does not check): each must fit. 0x08, built in init_reply, is
 * checked there. */
_Static_assert(sizeof in.q <= BSK_MSG_MAX, "the longest init request fits in a message");
_Static_assert(sizeof INIT07 <= sizeof in.q && sizeof INIT3F <= sizeof in.q && sizeof INIT0B <= sizeof in.q &&
                   sizeof INIT09 <= sizeof in.q && sizeof INIT0D <= sizeof in.q && sizeof INIT10 <= sizeof in.q &&
                   sizeof INIT0A <= sizeof in.q,
               "each init request fits in in.q");

/* Only correlated initialization identity/name replies may change recognition and bench_core
 * admission; unsolicited identity must not reclassify a running session. */
static void init_recognize(void)
{
    static const uint16_t codes[] = {LT2_135, 9, 12, 13, 20, 21, 23, 0xC938, 0xC93A};
    const lens_rx_t *l = lens_rx();
    bool y = !strncmp(l->name, "SAMYANG ", 8) || !strncmp(l->name, "LK SAMYANG ", 11);
    for (size_t i = 0; !y && i < sizeof codes / sizeof codes[0]; i++) y = codes[i] == l->lens_type2;
    in.lens = !y ? BSK_BENCH_OTHER : l->lens_type2 == LT2_135 ? BSK_BENCH_SAMYANG135 : BSK_BENCH_SAMYANG;
    bsk_txn_samyang(in.lens);
}

bsk_bench_lens_t init_lens(void) { return in.lens; }

/* A recognized Samyang (init_recognize), the 135 included, read from the declaration with no
 * second stored value. */
static bool samyang(void) { return in.lens != BSK_BENCH_OTHER; }

/* The board presents itself to a Samyang as a modern body. Bit 0x04 clears the flag our
 * initialization 0x01 sets (FF 01 00 at offsets 6-8, samyang.md § 5.3): without it the 135
 * forces M1=AF/M2=MF in RAM; with it, it applies the Custom-switch configuration stored in its
 * flash (factory M1=AF, M2=APERTURE, § 5.2). Ring role still follows reported offset 62
 * (ring.c). Bit 0x02 also selects 0x05 fields. No other lens receives flags. */
static uint8_t body08_flags(void) { return samyang() ? 0x06 : 0x00; }


static void ask(q_t st, const uint8_t *msg, uint16_t len, uint32_t ms)
{
    in.step = st;
    memcpy(in.q, msg, len);
    in.q_len = len;
    in.q_ms = ms;
    in.sends = 1;
    /* The supervisor consumes immediate FAILED state on its next request check. */
    (void)bsk_txn_request(msg, len, ms, in.now);
}

static void ask01(void)
{
    in.tries01 = 1;
    ask(S_Q01, INIT01, sizeof INIT01, in.p.init_ms);
}

/* For a recognized Samyang, cyclic traffic starts during the 0x10, then init_end calls here
 * again: both calls must stay idempotent. */
static void loop_start(void)
{
    lens_rx_loop();
    bsk_txn_loop(true);
}

/* Even a sequence stopped at a missing required reply starts the loop and lets the supervisor
 * wait for its first 0x05. */
static void init_end(void)
{
    loop_start();
    in.next = INIT_END;
}


/* Never retry 0x10: it restarts homing. 0x0A is also non-idempotent on supported handlers (see
 * INIT0A). 0x01 has its own reset/attempt budget. */
static bool idempotent(q_t st)
{
    return st == S_Q07 || st == S_Q3F || st == S_Q08 || st == S_Q0B || st == S_Q09 || st == S_Q0D;
}

static bool resend(bsk_err_t why)
{
    if (!idempotent(in.step)) return false;
    if (in.sends >= SENDS) {
        bsk_journal_giveup(in.q[0], why);
        return false;
    }
    in.sends++;
    bsk_journal_resend(in.q[0], (uint8_t)in.sends, why);
    (void)bsk_txn_request(in.q, in.q_len, in.q_ms, in.now);
    return true;
}

init_next_t init_reply(bool ok, const bsk_frame_t *r, bsk_err_t why, uint64_t now)
{
    uint8_t m08[9] = {0x08, 0, 0, 0, 0, 0, 0, 0, 0};
    _Static_assert(sizeof m08 <= sizeof in.q, "the 0x08 fits in in.q");
    in.now = now;
    in.next = INIT_ASKING;
    if (ok && !lens_rx_full(r)) {
        ok = false;
        why = E_FRAMING;
    }
    if (!ok && resend(why)) return in.next;
    switch (in.step) {
    case S_Q01:
        if (ok) ask(S_Q07, INIT07, sizeof INIT07, in.p.init_ms);
        else if (in.tries01 < TRIES01) {
            in.tries01++;
            ask(S_Q01, INIT01, sizeof INIT01, in.p.init_ms);
        } else if (!in.reset_done) {
            in.reset_done = true;
            ask(S_RESET0A, INIT0A, sizeof INIT0A, in.p.info_ms);
        } else {
            in.next = INIT_FAIL;
        }
        break;
    /* Restart full initialization even if the soft-reset reply was lost. */
    case S_RESET0A:
        ask01();
        break;
    case S_Q07:
        if (ok) {
            lens_rx_id(r);
            init_recognize();
        }
        ask(S_Q3F, INIT3F, sizeof INIT3F, in.p.name_ms);
        break;
    /* Missing name is tolerated; LensType2 can still establish recognition. */
    case S_Q3F:
        if (ok && lens_rx_name(r)) init_recognize();
        m08[1] = body08_flags();
        /* Log configuration once per initialization, not on every retry. */
        bsk_journal_body08(m08[1], samyang());
        ask(S_Q08, m08, sizeof m08, in.p.info_ms);
        break;
    case S_Q08:
        ask(S_Q0B, INIT0B, sizeof INIT0B, in.p.init_ms);
        break;
    /* A missing required reply ends the remaining sequence and hands control back to loop
     * observation. */
    case S_Q0B:
        if (ok) ask(S_Q09, INIT09, sizeof INIT09, in.p.init_ms);
        else init_end();
        break;
    case S_Q09:
        if (ok) ask(S_Q0D, INIT0D, sizeof INIT0D, in.p.init_ms);
        else init_end();
        break;
    case S_Q0D:
        if (!ok) {
            init_end();
            break;
        }
        ask(S_Q10, INIT10, sizeof INIT10, in.p.init_home_ms);
        /* Recognized Samyang needs cyclic traffic during its initialization homing. */
        if (samyang() && bsk_txn_state() == TXN_WAIT) loop_start();
        break;
    case S_Q10:
        if (ok && lens_rx_home_failed(r)) in.next = INIT_HOME_FAILED;
        else if (ok) ask(S_Q0A, INIT0A, sizeof INIT0A, in.p.info_ms);
        else init_end();
        break;
    case S_Q0A:
        in.init_done = ok;
        init_end();
        break;
    }
    return in.next;
}


void init_params(const bsk_session_params_t *p)
{
    memset(&in, 0, sizeof in);
    in.p = *p;
}

void init_start(uint64_t now)
{
    in.now = now;
    ask01();
}

void init_forget(void)
{
    in.reset_done = in.init_done = false;
    init_recognize();
}

bool init_done(void) { return in.init_done; }

bool init_homing(void) { return in.step == S_Q10 && in.next == INIT_ASKING; }
