/* USB command translation and response formatting. Wire syntax is defined in 7_Docs/PROTOCOL.md;
 * session admission and execution remain in SESSION. Called on the session task through
 * host_usb.c. */
#include "bsk_host.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bsk_bench_core.h"
#include "bsk_contract.h"
#include "bsk_journal.h"
#include "bsk_led.h"
#include "bsk_sensor.h"
#include "bsk_session.h"
#include "lens_names.h"

static struct {
    const char  *version;
    const char  *reset;
    uint64_t   (*clock)(void);
    uint32_t     seq;
    /* Sequence currently being submitted; used to associate synchronous acknowledgements. */
    uint32_t     pend_seq;
    bsk_cmd_op_t pend_op;
    bsk_ack_t    pend_last;
    /* An in-flight GOTO or MOVE whose final acknowledgement updates the movement result. */
    bool         fly;
    uint32_t     fly_seq;
    char         last_op[48];
    const char  *move_rc;
    /* Result returned by `g`; updated alongside move_rc when a tracked movement ends. */
    const char  *move_end;
    uint16_t     unconfirmed;
    /* Moonlite :SN target retained for :FG# and :GN# until board restart. */
    uint32_t     target;
    bool         have_target;
    bool         pos_have;     /* Last valid position and the identity published with it. */
    int32_t      pos;
    uint32_t     pos_product;
    char         pos_name[BSK_LENS_NAME_SIZE];
    /* A deferred reply (bsk_host_later): waiting for lt_seq's final acknowledgement, then
     * received in lt_ack and not yet returned. */
    bool         lt_wait;
    bool         lt_done;
    uint32_t     lt_seq;
    /* CMD_LENS_CUSTOM; CMD_FOCUS_STOP (q, its 0x1C held until the 0x04); CMD_SET_MARK or
     * CMD_CLEAR_MARK (js/jx, the mark write to the store). */
    bsk_cmd_op_t lt_op;
    bsk_ack_t    lt_ack;
    bool         sht_known;
} h;

/* Pointer-identity sentinels; never modified (bsk_host.h). */
const char BSK_HOST_LATER[] = "";
const char BSK_HOST_DUMP[] = "";

static void put(char *out, size_t cap, const char *s) { snprintf(out, cap, "%s", s); }


static void later(uint32_t seq, bsk_cmd_op_t op)
{
    h.lt_wait = true;
    h.lt_seq = seq;
    h.lt_op = op;
}

static void on_ack(const bsk_ack_t *a, const bsk_status_t *st)
{
    if (a->result == ACK_ACCEPTED) {
        if (a->seq == BSK_SEQ_BOARD) {
            h.fly = true;
            h.fly_seq = a->seq;
        } else if (a->seq == h.pend_seq && (h.pend_op == CMD_FOCUS_GOTO || h.pend_op == CMD_FOCUS_MOVE)) {
            h.fly = true;
            h.fly_seq = a->seq;
        } else if (a->seq == h.pend_seq && h.pend_op == CMD_LENS_CUSTOM) {
            later(a->seq, CMD_LENS_CUSTOM);
        }
        return;
    }
    if (h.lt_wait && a->seq == h.lt_seq) {
        h.lt_wait = false;
        h.lt_done = true;
        h.lt_ack = *a;
        return;
    }
    if (!h.fly || a->seq != h.fly_seq) return;
    h.fly = false;
    if (a->result == ACK_COMPLETED) {
        h.move_rc = "ok";
    } else {
        h.move_rc = st->session_state == SESSION_READY ? bsk_err_token(a->reason) : "-";
    }
    h.move_end = h.move_rc;
}

/* Missing identity fields during restart do not mean a different lens: 0x07 can arrive before
 * the 0x3F name. Invalidate the cached position only on OFF or a differing published identity
 * field. */
static void keep_position(const bsk_status_t *st)
{
    bool other = (st->lens_id_product && st->lens_id_product != h.pos_product) ||
                 (st->lens_name[0] && strcmp(st->lens_name, h.pos_name));
    if (st->session_state == SESSION_OFF || other) h.pos_have = false;
    if (!st->position_valid) return;
    h.pos_have = true;
    h.pos = st->focus_position;
    h.pos_product = st->lens_id_product;
    memcpy(h.pos_name, st->lens_name, sizeof h.pos_name);
}

/* Drain all acknowledgements even when the submitter wants only its first one: later
 * acknowledgements can complete older operations or the command just submitted. */
static void observe_(uint32_t want, bsk_ack_t *first)
{
    bsk_status_t st;
    bsk_ack_t a;
    bool got = false;
    bsk_session_status(&st);
    keep_position(&st);
    while (bsk_session_ack(&a)) {
        if (first && !got && a.seq == want) {
            *first = a;
            got = true;
        }
        if (first && a.seq == want) h.pend_last = a;
        on_ack(&a, &st);
    }
    if (st.stop_unconfirmed != h.unconfirmed) h.move_end = "unconfirmed";
    h.unconfirmed = st.stop_unconfirmed;
    if (st.session_state == SESSION_READY) put(h.last_op, sizeof h.last_op, "boot:ok");
    else if (st.session_state == SESSION_FAULT)
        snprintf(h.last_op, sizeof h.last_op, "boot:er:\"%s\"", bsk_err_token(st.last_error));
}

static const char *sensor_why(bsk_sensor_st_t st)
{
    switch (st) {
    case BSK_SENSOR_NACK: return "nack";
    case BSK_SENSOR_CRC: return "crc";
    case BSK_SENSOR_BUS: return "bus";
    /* NONE cannot follow a valid reading; the remaining loss reason is STALE. */
    default: return "stale";
    }
}

/* Log transitions between valid and unavailable sensor readings, at observation time. Value
 * changes and changes between failure reasons do not emit a new line. */
static void observe_sensor(void)
{
    bsk_sensor_t v;
    bsk_sensor_read(&v);
    if ((v.st == BSK_SENSOR_OK) == h.sht_known) return;
    h.sht_known = v.st == BSK_SENSOR_OK;
    bsk_journal_sht40(h.sht_known ? NULL : sensor_why(v.st));
}

void bsk_host_observe(void)
{
    observe_(0, NULL);
    observe_sensor();
}



/* SESSION acknowledges submission synchronously. Drain immediately so the caller receives
 * admission while on_ack also observes any completion. A command left without an acknowledgement
 * has no server, so it reads as a refusal for lack of capability: ACK_ACCEPTED is the enum's
 * zero, and a zeroed result would answer `ok`. */
static bsk_ack_t deposit(bsk_cmd_op_t op, int32_t arg)
{
    bsk_cmd_t c = {.op = op, .arg = arg};
    bsk_ack_t first = {.result = ACK_REJECTED, .reason = E_NOCAP};
    if (++h.seq == BSK_SEQ_BOARD) ++h.seq;
    c.seq = h.seq;
    h.pend_seq = c.seq;
    h.pend_op = op;
    bsk_session_command(&c);
    observe_(c.seq, &first);
    return first;
}

/* Wire error responses must never contain `ok` (PROTOCOL.md section 1). This mapping also
 * handles failed deferred operations. */
static void refusal(char *out, size_t cap, bsk_err_t why)
{
    switch (why) {
    case E_BUSY: put(out, cap, "er busy"); break;
    case E_LIMIT: put(out, cap, "er range limits"); break;
    case E_NOCAP: put(out, cap, "er nocap"); break;
    case E_FORBIDDEN: put(out, cap, "er refused"); break;
    case E_STORE: put(out, cap, "er store"); break;
    default: snprintf(out, cap, "er link %s", bsk_err_token(why)); break;
    }
}

static void command(bsk_cmd_op_t op, int32_t arg, char *out, size_t cap)
{
    bsk_ack_t a = deposit(op, arg);
    if (a.result == ACK_ACCEPTED) put(out, cap, "ok");
    else refusal(out, cap, a.reason);
}

/* q/js/jx reply on completion, not acceptance. Their final acknowledgement may already have
 * arrived during submission; otherwise bsk_host_later supplies the response. */
static void final(char *out, size_t cap)
{
    if (h.pend_last.result == ACK_ACCEPTED) later(h.pend_seq, h.pend_op);
    else if (h.pend_last.result == ACK_FAILED) refusal(out, cap, h.pend_last.reason);
    else put(out, cap, "ok");
}


static bool is_ready(const bsk_status_t *st) { return st->session_state == SESSION_READY; }

static bool in_sequence(const bsk_status_t *st)
{
    return st->session_state != SESSION_OFF && st->session_state != SESSION_READY && st->session_state != SESSION_FAULT;
}

static const char *not_ready(const bsk_status_t *st, bool core)
{
    if (st->session_state == SESSION_OFF) return core ? "nc" : "er nolens";
    if (st->session_state == SESSION_FAULT) return "er fault";
    return "er busy boot";
}

static bool identified(const bsk_status_t *st) { return st->lens_name[0] || st->lens_id_product; }

static void identity(const bsk_status_t *st, char *out, size_t cap)
{
    const char *n = st->lens_id_product ? lens_name_lookup((uint16_t)st->lens_id_product) : NULL;
    if (st->lens_name[0]) put(out, cap, st->lens_name);
    else if (n) put(out, cap, n);
    else if (st->lens_id_product) snprintf(out, cap, "#%lu", (unsigned long)st->lens_id_product);
    else put(out, cap, "-");
}

static void mark(const bsk_status_t *st, char *out, size_t cap)
{
    if (st->mark_valid) snprintf(out, cap, "%ld", (long)st->mark_position);
    else put(out, cap, "-");
}

/* Convert f-numbers at the host boundary; SESSION retains aperture codes in units of 256(Av +
 * 16). */

/* 256(Av + 16) code of an f-number x10, round(512 * log2(f) + 4096), in integers. aperture_line
 * validates the target against a range within the domain of codes, so fnum_x10 is from 5, f/0.5,
 * to 2561, the top of the domain plus the 0.05 it tolerates.
 *
 * No log2: the newlib of the board's toolchain defines log2(x) as log(x) / ln 2, so it costs the
 * log these lines avoid, unlike a host libc where it is a function of its own. Squaring a
 * mantissa in [1, 2) doubles its log2, so each squaring gives one binary digit of it, a carry
 * bringing the mantissa back into [1, 2). Ten digits round to the code. Truncating to 31 bits
 * loses about 1e-9 in log2, far from the rounding edge nearest to an f-number of the domain,
 * f/84.3, 2e-7 away. */
static uint16_t ap_code_from_fnum_x10(uint16_t fnum_x10)
{
    uint32_t den = 5, code = 0x0E00; /* f/0.5; doubling f adds 512 */
    while (fnum_x10 >= 2 * den) {
        den *= 2;
        code += 512;
    }
    uint32_t m = (uint32_t)(((uint64_t)fnum_x10 << 31) / den);
    uint32_t digits = 0;
    for (int k = 0; k < 10; k++) {
        uint64_t sq = (uint64_t)m * m;
        digits *= 2;
        if (sq >> 63) {
            digits++;
            m = (uint32_t)(sq >> 32);
        } else {
            m = (uint32_t)(sq >> 31);
        }
    }
    return (uint16_t)(code + (digits + 1) / 2);
}

/* f-number x10 from a 256(Av + 16) code, snapped to the conventional third-stop label within half
 * a third (exact Av 9 is f/22.6, which everyone calls f/22); otherwise the exact value. Codes come
 * from SESSION, always within BSK_AP_CODE_MIN/MAX: f/0.5 to f/256, 5 to 2560. The labels are the
 * name column of SESSION's scale (BSK_APERTURE_THIRDS), shared with ring.c, in ascending order.
 *
 * `o` and `a` are served on the session task, which a core without an FPU leaves to software
 * doubles, every second while a client polls them: one pow per conversion and no log. Distances
 * are ratios. Of two labels L <= f < H, H is the nearer when H / f < f / L, that is L * H < f * f;
 * a label T is within half a third when |ln(T / f)| < 0.06, that is e^-0.06 < T / f < e^0.06. */
#define HALF_THIRD_BELOW 0.9417645335842487 /* e^-0.06 */
#define HALF_THIRD_ABOVE 1.0618365465453596 /* e^0.06 */
#define FNUM(code, fnum) fnum,
static const uint16_t thirds[] = {BSK_APERTURE_THIRDS(FNUM)};
#undef FNUM
static uint16_t fnum_x10_from_ap_code(uint16_t code)
{
    const size_t n = sizeof thirds / sizeof thirds[0];
    double av = code / 256.0 - 16.0;
    double f = 10.0 * pow(2.0, av / 2.0);
    /* An integer label is <= f exactly when it is <= the integer part of f: the search compares
     * integers. Outside the scale, both neighbours are the label at its end. */
    uint16_t whole = (uint16_t)f;
    size_t i = 0;
    while (i < n && thirds[i] <= whole) i++;
    uint16_t below = thirds[i ? i - 1 : 0], above = thirds[i < n ? i : n - 1];
    uint16_t best = (uint32_t)below * above < f * f ? above : below;
    double ratio = best / f;
    return ratio > HALF_THIRD_BELOW && ratio < HALF_THIRD_ABOVE ? best : (uint16_t)lround(f);
}

static bool aperture_get(const bsk_status_t *st, uint16_t *mn, uint16_t *mx)
{
    if (!(st->capabilities & CAP_APERTURE)) return false;
    *mn = fnum_x10_from_ap_code(st->aperture_min);
    *mx = fnum_x10_from_ap_code(st->aperture_max);
    return true;
}

/* Readback may echo an unclamped request, so clamp valid readings to the advertised range. Zero
 * means unavailable and must not be converted into a plausible boundary value. */
static bool aperture_cur(const bsk_status_t *st, uint16_t mn, uint16_t mx, uint16_t *cur)
{
    if (!st->aperture_current) return false;
    *cur = fnum_x10_from_ap_code(st->aperture_current);
    if (*cur < mn) *cur = mn;
    if (*cur > mx) *cur = mx;
    return true;
}

/* Keep Pinefeat errors within 15 characters; clients query the range separately with a. */
static void aperture_line(const char *arg, const bsk_status_t *st, char *out, size_t cap)
{
    uint16_t cur = 0, mn, mx;
    char *end;
    double v, target;
    bool rel = *arg == '+' || *arg == '-';
    if (!aperture_get(st, &mn, &mx)) {
        put(out, cap, "er nocap ap");
        return;
    }
    if (!*arg) {
        snprintf(out, cap, "%u.%u-%u", (unsigned)(mn / 10), (unsigned)(mn % 10), (unsigned)(mx / 10));
        return;
    }
    if (!isdigit((unsigned char)arg[0]) && arg[0] != '+' && arg[0] != '-' && arg[0] != '.') {
        put(out, cap, "er range num");
        return;
    }
    v = strtod(arg, &end);
    if (end == arg || *end != 0 || !isfinite(v)) {
        put(out, cap, "er range num");
        return;
    }
    if (rel && !aperture_cur(st, mn, mx, &cur)) {
        put(out, cap, "er nocap ap");
        return;
    }
    /* v is finite and cur / 10.0 is at most 6553.5, so target is finite and the range judges it. */
    target = rel ? cur / 10.0 + v : v;
    if (target < mn / 10.0 - 0.05 || target > mx / 10.0 + 0.05) {
        put(out, cap, "er range ap");
        return;
    }
    command(CMD_APERTURE_SET, ap_code_from_fnum_x10((uint16_t)(target * 10 + 0.5)), out, cap);
}

static void aperture_now(const bsk_status_t *st, char *out, size_t cap)
{
    uint16_t cur, mn, mx;
    if (!aperture_get(st, &mn, &mx)) put(out, cap, "er nocap ap");
    else if (!aperture_cur(st, mn, mx, &cur)) put(out, cap, "er link aperture");
    else snprintf(out, cap, "%u.%u", (unsigned)(cur / 10), (unsigned)(cur % 10));
}



/* Continue checking all characters after overflow, but stop accumulating once the value exceeds
 * 65535. Callers reject that sentinel range; this avoids integer wraparound on long input. */
static bool number(const char *s, uint32_t *v)
{
    if (!*s) return false;
    for (*v = 0; *s; s++) {
        if (*s < '0' || *s > '9') return false;
        if (*v <= 0xFFFF) *v = *v * 10 + (uint32_t)(*s - '0');
    }
    return true;
}

/* Keep syntax/wire-domain errors distinct from SESSION's measured-limit rejection. */
static void focus_cmd(const char *a, const bsk_status_t *st, char *out, size_t cap)
{
    bool rel = *a == '+' || *a == '-';
    uint32_t v;
    int32_t d;
    if (!number(rel ? a + 1 : a, &v)) {
        put(out, cap, "er range num");
        return;
    }
    if (v > 0xFFFF) {
        put(out, cap, "er range 65535");
        return;
    }
    if (!rel) {
        command(CMD_FOCUS_GOTO, (int32_t)v, out, cap);
        return;
    }
    d = *a == '-' ? -(int32_t)v : (int32_t)v;
    if (st->position_valid && (st->focus_position + d < 0 || st->focus_position + d > 0xFFFF)) put(out, cap, "er range 65535");
    else command(CMD_FOCUS_MOVE, d, out, cap);
}

static void mark_line(const char *l, const bsk_status_t *st, char *out, size_t cap)
{
    if (!l[1]) {
        if (is_ready(st) || (st->session_state == SESSION_FAULT && identified(st))) mark(st, out, cap);
        else put(out, cap, st->session_state == SESSION_FAULT ? "er nolens" : not_ready(st, false));
    } else if (strcmp(l, "js") && strcmp(l, "jx") && strcmp(l, "jg")) {
        put(out, cap, "er nocap");
    } else if (!is_ready(st)) {
        put(out, cap, not_ready(st, false));
    } else if (l[1] == 's' || l[1] == 'x') {
        bsk_ack_t a = l[1] == 's' ? deposit(CMD_SET_MARK, BSK_MARK_HERE) : deposit(CMD_CLEAR_MARK, 0);
        if (a.result == ACK_ACCEPTED) final(out, cap);
        else refusal(out, cap, a.reason);
    /* jg submits the stored position directly, without an approach sequence. */
    } else if (st->mark_valid) {
        command(CMD_FOCUS_GOTO, st->mark_position, out, cap);
    } else {
        put(out, cap, "er range nomark");
    }
}

static void reboot(const bsk_status_t *st, char *out, size_t cap)
{
    bsk_ack_t a;
    if (st->session_state == SESSION_OFF && !st->held) {
        put(out, cap, "er nolens");
        return;
    }
    a = st->session_state == SESSION_FAULT ? deposit(CMD_CLEAR_FAULT, 0) : deposit(CMD_ATTACH, 0);
    if (a.result == ACK_ACCEPTED) {
        put(out, cap, "ok");
    } else if (a.reason == E_BUSY) {
        put(out, cap, "er busy move");
    } else {
        refusal(out, cap, a.reason);
    }
}

static void power(const char *l, const bsk_status_t *st, char *out, size_t cap)
{
    bsk_ack_t a;
    if (!strcmp(l, "p1")) {
        /* p1 is idempotent outside OFF/FAULT: restarting would discard the active session.
         * Explicit restart uses b instead. */
        if (st->session_state != SESSION_OFF && st->session_state != SESSION_FAULT) {
            put(out, cap, "ok");
            return;
        }
        command(CMD_ATTACH, 0, out, cap);
    } else if (!strcmp(l, "p0")) {
        a = deposit(CMD_DETACH, 0);
        if (a.result == ACK_ACCEPTED) {
            put(out, cap, "ok");
        } else if (in_sequence(st)) {
            put(out, cap, "er busy boot");
        } else {
            refusal(out, cap, a.reason);
        }
    } else {
        put(out, cap, "er nocap");
    }
}

static const char *tristate(uint8_t v) { return v == BSK_YES ? "1" : v == BSK_NO ? "0" : "-"; }

static const char *ring_role(uint8_t r) { return r == RING_APERTURE ? "ap" : r == RING_FOCUS ? "focus" : "-"; }

/* Compact status consumed by the web UI and INDI. Keep diagnostics in DEBUG and preserve the
 * key=value wire format defined in PROTOCOL.md section 5. */
static void line_t(const bsk_status_t *st, char *out, size_t cap)
{
    snprintf(out, cap, "ext=1 present=%d boot_state=%s busy=%s power_off=%d last_op=%s mf=%s oss=%s ring=%s",
             st->session_state != SESSION_OFF, bsk_state_name(st->session_state), in_sequence(st) ? "boot" : "-", st->held,
             h.last_op, tristate(st->mf), tristate(st->oss), ring_role(st->ring));
}

/* Condensation threshold from WMO-No. 8, CIMO Guide, Part I, chapter 4, annex 4.B: invert water
 * saturation above freezing and ice saturation below it (below 0 C the threshold is the frost point).
 * RH is water-referenced; the pressure enhancement factor cancels.
 * The SHT40 integration assumes water-referenced RH below freezing too; its datasheet does not
 * specify this. Reject values outside the adopted formula domain rather than publish a plausible
 * extrapolation.
 * Compute on demand in HOST so floating-point work stays off the sensor task, whose stack margin is
 * the smallest DEBUG reports on the board (stack_sensor=1672). */
static bool condensation(const bsk_sensor_t *v, long *c)
{
    double t = v->t_c / 100.0, l, x;
    if (v->rh_c == 0 || v->t_c > 6000) return false;
    l = log(v->rh_c / 10000.0) + 17.62 * t / (243.12 + t);
    x = l >= 0 ? 243.12 * l / (17.62 - l) : 272.62 * l / (22.46 - l);
    if (x < -65.0) return false;
    *c = lround(100.0 * x);
    return true;
}

/* Format the sign separately so negative fractions such as -0.50 survive integer division. */
static void climate(char *out, size_t cap)
{
    bsk_sensor_t v;
    long t, c;
    size_t n;
    bsk_sensor_read(&v);
    if (v.st != BSK_SENSOR_OK) {
        put(out, cap, "-");
        return;
    }
    t = v.t_c < 0 ? -(long)v.t_c : (long)v.t_c;
    snprintf(out, cap, "%s%ld.%02ld %ld.%02ld", v.t_c < 0 ? "-" : "", t / 100, t % 100, (long)v.rh_c / 100,
             (long)v.rh_c % 100);
    n = strlen(out);
    if (!condensation(&v, &c)) {
        snprintf(out + n, cap - n, " -");
        return;
    }
    snprintf(out + n, cap - n, " %s%ld.%02ld", c < 0 ? "-" : "", labs(c) / 100, labs(c) % 100);
}

static void letter(const char *l, const bsk_status_t *st, char *out, size_t cap)
{
    bool ready = is_ready(st);
    bsk_ack_t a;
    uint32_t v;
    switch (l[0]) {
    case 'v':
        if (!l[1]) { put(out, cap, h.version); return; }
        break;
    case 't':
        if (!l[1]) { line_t(st, out, cap); return; }
        break;
    /* The Pinefeat speed command is deliberately ignored in every state (PROTOCOL.md). */
    case 's':
        put(out, cap, "ok");
        return;
    case 'e':
        if (!l[1]) {
            put(out, cap, ready ? (st->moving ? "y" : "n") : in_sequence(st) ? "y" : "n");
            return;
        }
        break;
    case 'f':
        if (!ready) put(out, cap, not_ready(st, true));
        else if (!l[1] && !st->position_valid) put(out, cap, "er link pos");
        else if (!l[1]) snprintf(out, cap, "%ld", (long)st->focus_position);
        else focus_cmd(l + 1, st, out, cap);
        return;
    case 'r':
        if (l[1]) break;
        if (!ready) put(out, cap, not_ready(st, true));
        else if (!st->limits_valid) put(out, cap, "er link limits");
        else snprintf(out, cap, "%ld-%ld", (long)st->focus_min, (long)st->focus_max);
        return;
    case 'd':
        if (l[1]) break;
        put(out, cap, ready ? "-" : not_ready(st, true));
        return;
    case 'a':
        if (!ready) put(out, cap, not_ready(st, true));
        else aperture_line(l + 1, st, out, cap);
        return;
    case 'c':
        if (l[1]) break;
        /* Pinefeat reads `r` after this compatibility response (PROTOCOL.md). */
        put(out, cap, ready ? "ok" : not_ready(st, true));
        return;
    case 'o':
        if (l[1]) break;
        if (ready || (st->session_state == SESSION_FAULT && identified(st))) aperture_now(st, out, cap);
        else put(out, cap, st->session_state == SESSION_FAULT ? "er nolens" : not_ready(st, false));
        return;
    case 'l':
        if (l[1]) break;
        put(out, cap, "er nocap focal");
        return;
    case 'i':
        if (l[1]) break;
        if (ready || (st->session_state == SESSION_FAULT && identified(st))) identity(st, out, cap);
        else put(out, cap, st->session_state == SESSION_FAULT ? "er nolens" : not_ready(st, false));
        return;
    case 'n':
    case 'w':
        if (l[1]) break;
        put(out, cap, "er nocap");
        return;
    case 'k':
        if (!l[1]) snprintf(out, cap, "%u", (unsigned)bsk_led_ceiling());
        else if (number(l + 1, &v) && bsk_led_ceiling_set(v)) put(out, cap, "ok");
        else put(out, cap, "er range 0 100");
        return;
    case 'g':
        if (l[1]) break;
        put(out, cap, h.move_end);
        return;
    case 'q':
        if (l[1]) break;
        a = deposit(CMD_FOCUS_STOP, 0);
        if (a.result == ACK_ACCEPTED) final(out, cap);
        else put(out, cap, "er busy home");
        return;
    case 'p':
        power(l, st, out, cap);
        return;
    case 'b':
        if (l[1]) break;
        reboot(st, out, cap);
        return;
    case 'm':
        if (l[1] < '0' || l[1] > '9') break;
        if (!ready) put(out, cap, not_ready(st, true));
        else focus_cmd(l + 1, st, out, cap);
        return;
    case 'j':
        mark_line(l, st, out, cap);
        return;
    case 'z':
        if (l[1]) break;
        climate(out, cap);
        return;
    case 'x':
        /* Use 64-bit uptime in milliseconds: 32-bit wraparound after 49.7 days could look like
         * another reset with the same cause to the driver. */
        if (l[1]) break;
        snprintf(out, cap, "%s %llu", h.reset, (unsigned long long)(h.clock() / 1000));
        return;
    default:
        break;
    }
    put(out, cap, "er nocap");                            /* a line PROTOCOL.md does not know (§ 1, rule 5) */
}


static bool word(const char *w, size_t n, const char *ref)
{
    if (strlen(ref) != n) return false;
    for (size_t i = 0; i < n; i++)
        if (toupper((unsigned char)w[i]) != ref[i]) return false;
    return true;
}

/* Keep existing DEBUG keys in wire order; append new diagnostics (PROTOCOL.md). */
static void debug(char *out, size_t cap)
{
    static const char *const NVS[] = {"ok", "erased", "er"};   /* Indexed by bsk_store_nvs_t. */
    bsk_session_debug_t d;
    bsk_host_stacks_t k;
    bsk_host_heap_t m;
    size_t n;
    bsk_session_debug(&d);
    bsk_host_stacks(&k);
    bsk_host_heap(&m);
    snprintf(out, cap,
             "ok reset=%s dropped=%lu move_rc=%s refused=%lu evq_drop=%lu ev_back=%lu ev_back_us=%lu tx_wait_us=%lu "
             "tx_timeout=%lu pair_late=%lu pair_late_us=%lu "
             "stack_session=%lu stack_phy=%lu stack_usb_rx=%lu stack_store=%lu stack_journal=%lu fault_motor=%lu "
             "fault_logic=%lu stack_sensor=%lu nvs=%s",
             h.reset, (unsigned long)bsk_journal_dropped(), h.move_rc, (unsigned long)bsk_bench_refused(),
             (unsigned long)d.evq_drop, (unsigned long)d.ev_back, (unsigned long)d.ev_back_us, (unsigned long)d.tx_wait_us,
             (unsigned long)d.tx_timeout, (unsigned long)d.pair_late, (unsigned long)d.pair_late_us,
             (unsigned long)k.session, (unsigned long)k.phy, (unsigned long)k.usb_rx, (unsigned long)k.store,
             (unsigned long)k.journal, (unsigned long)d.fault_motor, (unsigned long)d.fault_logic,
             (unsigned long)k.sensor, NVS[d.nvs]);
    n = strlen(out);
    snprintf(out + n, cap - n, " heap_free=%lu heap_min=%lu", (unsigned long)m.free_now, (unsigned long)m.free_min);
}

/* Validate Custom syntax before checking session state, preserving error precedence. Digit
 * meanings are defined by CMD_LENS_CUSTOM. */
static bool custom(const char *a, char *out, size_t cap)
{
    const char *t[3];
    size_t n[3];
    int k = 0;
    int32_t arg;
    bsk_status_t st;
    bsk_ack_t ack;
    for (; k < 3; k++) {
        while (*a == ' ' || *a == '\t') a++;
        if (!*a) break;
        t[k] = a;
        for (n[k] = 0; a[n[k]] && a[n[k]] != ' ' && a[n[k]] != '\t'; n[k]++) {}
        a += n[k];
    }
    if (k == 1 && word(t[0], n[0], "READ")) {
        arg = -1;
    } else if (k == 2 && word(t[0], n[0], "WRITE") && n[1] == 2 && t[1][0] >= '0' && t[1][0] <= '2' && t[1][1] >= '0' &&
               t[1][1] <= '2') {
        arg = (t[1][0] - '0') << 4 | (t[1][1] - '0');
    } else {
        put(out, cap, "er range CUSTOM READ|WRITE <0-2><0-2>");
        return false;
    }
    bsk_session_status(&st);
    if (!is_ready(&st)) {
        put(out, cap, not_ready(&st, false));
        return false;
    }
    ack = deposit(CMD_LENS_CUSTOM, arg);
    if (ack.result == ACK_ACCEPTED) return true;
    if (ack.reason == E_NOCAP) put(out, cap, "er nocap custom");
    else refusal(out, cap, ack.reason);
    return false;
}

/* Return the start of a's single blank-delimited word; n is 0 unless there is exactly one. */
static const char *one_word(const char *a, size_t *n)
{
    const char *e;
    while (*a == ' ' || *a == '\t') a++;
    for (*n = 0; a[*n] && a[*n] != ' ' && a[*n] != '\t'; ++*n) {}
    for (e = a + *n; *e == ' ' || *e == '\t'; e++) {}
    if (*e) *n = 0;
    return a;
}

/* CAPTURE START|STOP|DUMP (PROTOCOL.md § 3.2) records LOG ALL lines (bsk_journal.h) in any state,
 * with or without a lens: nothing is sent to the lens and nothing is written to flash. The word is
 * case-insensitive, like LOG's. DUMP returns BSK_HOST_DUMP with the head line in out. */
static const char *capture(const char *l, char *out, size_t cap)
{
    bsk_journal_capture_t s;
    size_t n;
    const char *a = one_word(l, &n);
    bsk_journal_capture(&s);
    if (word(a, n, "START")) {
        if (s.run) {
            put(out, cap, "er busy capture");
        } else {
            bsk_journal_capture_start();
            snprintf(out, cap, "ok size=%lu", (unsigned long)s.size);
        }
    } else if (word(a, n, "STOP")) {
        if (s.run) {
            bsk_journal_capture_stop();
            snprintf(out, cap, "ok lines=%lu bytes=%lu", (unsigned long)s.lines, (unsigned long)s.bytes);
        } else {
            put(out, cap, !s.have ? "er range empty" : s.full ? "er range full" : "er range stopped");
        }
    } else if (word(a, n, "DUMP")) {
        if (s.run) {
            put(out, cap, "er busy capture");
        } else if (!s.have) {
            put(out, cap, "er range empty");
        } else {
            snprintf(out, cap, "ok capture lines=%lu bytes=%lu full=%d", (unsigned long)s.lines, (unsigned long)s.bytes,
                     s.full);
            return BSK_HOST_DUMP;
        }
    } else {
        put(out, cap, "er range CAPTURE START|STOP|DUMP");
    }
    return "\n";
}

/* Lab lines: LOG, DEBUG, CUSTOM, CAPTURE; any other upper-case line is er nocap. Returns a
 * suffix as bsk_host_line does. */
static const char *lab(const char *l, char *out, size_t cap)
{
    const char *a;
    size_t n;
    if (!strcmp(l, "DEBUG")) {
        debug(out, cap);
        return "\n";
    }
    if (!strncmp(l, "CUSTOM", 6) && (!l[6] || l[6] == ' ' || l[6] == '\t'))
        return custom(l + 6, out, cap) ? BSK_HOST_LATER : "\n";
    if (!strncmp(l, "CAPTURE", 7) && (!l[7] || l[7] == ' ' || l[7] == '\t')) return capture(l + 7, out, cap);
    if (strncmp(l, "LOG", 3) || (l[3] && l[3] != ' ' && l[3] != '\t')) {
        put(out, cap, "er nocap");
        return "\n";
    }
    a = one_word(l + 3, &n);                        /* The LOG prefix was checked above. */
    if (word(a, n, "ON")) bsk_journal_set(true, false);
    else if (word(a, n, "ALL")) bsk_journal_set(true, true);
    else if (word(a, n, "OFF")) bsk_journal_set(false, false);
    else {
        put(out, cap, "er range LOG ON|ALL|OFF");
        return "\n";
    }
    snprintf(out, cap, "ok log=%d all=%d", bsk_journal_on(), bsk_journal_all());
    return "\n";
}


static void hex4(char *out, size_t cap, int32_t v) { snprintf(out, cap, "%04X#", (unsigned)(v & 0xFFFF)); }

/* Moonlite has no unavailable-temperature representation, so return zero when the sensor reading
 * is invalid. The driver expects signed 16-bit half-degrees, rounded to nearest (PROTOCOL.md § 4). */
static int32_t moon_temperature(void)
{
    bsk_sensor_t v;
    bsk_sensor_read(&v);
    if (v.st != BSK_SENSOR_OK) return 0;
    return v.t_c < 0 ? -((-v.t_c + 25) / 50) : (v.t_c + 25) / 50;
}

static int32_t moon_position(const bsk_status_t *st)
{
    if (st->position_valid) return st->focus_position;
    return h.pos_have ? h.pos : 0;
}

/* cmd excludes ':' and '#'. Return "" for a response without line ending, or NULL for no
 * response. */
static const char *moonlite(const char *cmd, char *out, size_t cap)
{
    bsk_status_t st;
    bsk_session_status(&st);
    if (!strcmp(cmd, "GP")) { hex4(out, cap, moon_position(&st)); return ""; }
    if (!strcmp(cmd, "GN")) { hex4(out, cap, h.have_target ? (int32_t)h.target : moon_position(&st)); return ""; }
    if (!strcmp(cmd, "GI")) {
        letter("e", &st, out, cap);
        put(out, cap, !strcmp(out, "y") ? "01#" : "00#");
        return "";
    }
    /* The driver expects two digits with no '#' terminator for GV. */
    if (!strcmp(cmd, "GV")) { put(out, cap, "10"); return ""; }
    if (!strcmp(cmd, "GT")) { hex4(out, cap, moon_temperature()); return ""; }
    /* Temperature compensation coefficient. */
    if (!strcmp(cmd, "GC")) { put(out, cap, "00#"); return ""; }
    if (!strcmp(cmd, "GD")) { put(out, cap, "02#"); return ""; }     /* Speed. */
    if (!strcmp(cmd, "GH")) { put(out, cap, "00#"); return ""; }     /* Full-step mode. */
    if (!strncmp(cmd, "SN", 2)) {
        const char *p = cmd + 2; char *end; unsigned long v;
        while (*p == ' ') p++;
        v = strtoul(p, &end, 16);
        if (end != p && *end == 0 && v <= 0xFFFF) { h.target = (uint32_t)v; h.have_target = true; }
        return NULL;
    }
    if (!strcmp(cmd, "FG")) {
        if (h.have_target) deposit(CMD_FOCUS_GOTO, (int32_t)h.target);
        return NULL;
    }
    if (!strcmp(cmd, "FQ")) {
        deposit(CMD_FOCUS_STOP, 0);
        return NULL;
    }
    /* Unsupported Moonlite commands have no effect and receive no response (PROTOCOL.md section
     * 4). */
    return NULL;
}


void bsk_host_init(const char *version, const char *reset, uint64_t (*clock_us)(void))
{
    memset(&h, 0, sizeof h);
    h.version = version;
    h.reset = reset;
    h.clock = clock_us;
    put(h.last_op, sizeof h.last_op, "-:ok");
    h.move_rc = "-";
    h.move_end = "-";
}

const char *bsk_host_line(const char *line, char *out, size_t cap)
{
    bsk_status_t st;
    while (*line == ' ' || *line == '\t') line++;
    out[0] = '\0';
    if (*line == ':') return moonlite(line + 1, out, cap);
    if (*line >= 'A' && *line <= 'Z') return lab(line, out, cap);
    bsk_session_status(&st);
    letter(line, &st, out, cap);
    if (h.lt_wait) return BSK_HOST_LATER;
    return "\n";                                    /* one line per command (PROTOCOL.md § 1) */
}

/* Write all n bytes at the reader's pace: write takes what it can, possibly nothing, and is
 * offered the rest until the last byte. */
static void all(bsk_host_write_t write, void *ctx, const char *b, size_t n)
{
    while (n) {
        size_t w = write(b, n, ctx);
        b += w;
        n -= w;
    }
}

/* Head line, the recording as stored (each line with its terminator, bsk_journal.h), then the end
 * line repeating the line count. */
void bsk_host_dump(bool nl, const char *head, bsk_host_write_t write, void *ctx)
{
    bsk_journal_capture_t s;
    char end[48];
    bsk_journal_capture(&s);
    if (nl) all(write, ctx, "\n", 1);
    all(write, ctx, head, strlen(head));
    all(write, ctx, "\n", 1);
    all(write, ctx, bsk_journal_capture_data(), s.bytes);
    snprintf(end, sizeof end, "capture end lines=%lu\n", (unsigned long)s.lines);
    all(write, ctx, end, strlen(end));
}

const char *bsk_host_later(char *out, size_t cap)
{
    uint8_t d[BSK_CUSTOM_DATA];
    if (!h.lt_done) return BSK_HOST_LATER;
    h.lt_done = false;
    if (h.lt_ack.result != ACK_COMPLETED) {
        refusal(out, cap, h.lt_ack.reason);
        return "\n";
    }
    put(out, cap, "ok");
    if (h.lt_op != CMD_LENS_CUSTOM) return "\n";
    bsk_session_custom_data(d);
    for (size_t i = 0; i < sizeof d; i++) snprintf(out + 2 + 3 * i, cap - 2 - 3 * i, " %02X", (unsigned)d[i]);
    return "\n";
}
