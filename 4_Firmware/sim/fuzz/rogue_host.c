/* The rogue host (rogue_host.h): the board's framing copied by hand, the line grammar and what each line must receive.
 * Nothing here calls components/host/host.c: the bench judges host.c, it does not consult it.
 *
 * The expected forms, written by hand, command by command, from PROTOCOL.md (§ 1 the rules, § 2 the letter table and
 * § 2.1, § 3 and § 3.1 the upper-case commands, § 4 Moonlite, § 5 `t`, § 7 the replies of a start-up in progress; a
 * line PROTOCOL.md does not know replies `er nocap`). "The state" is the published
 * session state (bsk_session_status), read by the bench just before the line; "core" means the letters `f r a d c` and
 * `m<n>`, which return `nc` in OFF; "other" means the rest, `er nolens` in OFF:
 *
 *   state of a letter that needs the lens, outside READY (PROTOCOL.md § 1 rule 5, § 2 rows f, c, § 3.1 "Conditions",
 *   § 7 `boot_state`): OFF -> core `nc`, other `er nolens`; POWERING, IDENTIFYING, HOMING, RESTORING,
 *   RECOVERING -> `er busy boot`; FAULT -> `er fault`; `o`, `i`, `j` in FAULT: served if the identity is established (a
 *   name or a model code), `er nolens` otherwise.
 *
 *   v        the version passed to bsk_host_init, RHOST_VERSION (§ 2, `v`)
 *   f        READY: the position if position_valid, `er link pos` otherwise; elsewhere the state (core)
 *   f…       READY: digits (after `+` or `-` for a relative move), else `er range num`; above 65535, or a relative move
 *   m<d>…    leaving 0..65535 from the position read, `er range 65535`; otherwise submitted: `ok`, `er busy`,
 *            `er range limits` (§ 2, f<n>, f±n, m<n>); elsewhere the state (core), nothing submitted
 *   r        READY: `<min>-<max>`, the published limits, if limits_valid, `er link limits` otherwise; elsewhere the
 *            state (core)
 *   e        `y` while moving (READY) and in the sequence states, `n` otherwise (§ 2, `e`)
 *   g        `ok`, `aborted`, `stall`, `unconfirmed` or `-` (§ 2, `g`)
 *   a        READY: `<f>-<f>` with CAP_APERTURE, `er nocap ap` without; elsewhere the state (core)
 *   a…       READY: `ok`, `er range ap`, `er range num`, `er busy`, `er nocap ap`; elsewhere the state (core)
 *   d        READY: `-`; elsewhere the state (core)
 *   s…       `ok`, the speed ignored (§ 2, `s<n>`): the bench reads `s` followed by anything as `s<n>`
 *   c        READY: `ok`; elsewhere the state (core)
 *   o        served: `er nocap ap` without a range, `er link aperture` if the aperture
 *            is unknown (aperture_current at 0), `<f>` otherwise; elsewhere the state (other)
 *   l        `er nocap focal`
 *   j        served: the mark if mark_valid, `-` otherwise; elsewhere the state (other)
 *   js, jx   READY: `ok`, `er store`, `er busy`, `er range limits`, `er nocap`, or the deferred reply, `ok` or
 *            `er store`; elsewhere the state (other)
 *   jg       READY: `er range nomark` without a mark, nothing submitted; otherwise `ok`, `er busy`, `er range limits`;
 *            elsewhere the state (other)
 *   i        served: the published name if there is one, else a name from the table or `#<code>` if there is a model
 *            code, `-` otherwise; bytes 0x20..0x7E without `"`; elsewhere the state (other)
 *   k        the ceiling, which the bench keeps (100 at start); `k<n>`: `ok` for digits of value 0 to 100, the ceiling
 *            set, `er range 0 100` otherwise (§ 2, `k`)
 *   q        HOMING: `er busy home`; IDENTIFYING: `ok` or `er busy home`; READY and RESTORING: `ok`, `er busy`,
 *            `er link <token>`, or the deferred reply (`ok`, `er busy`, `er link <token>`); elsewhere `ok` (§ 2, `q`)
 *   p0       a start in progress: `er busy boot`; otherwise `ok` or `er busy` (§ 2, p0/p1)
 *   p1       OFF, FAULT: `ok` or `er busy`; elsewhere `ok`, nothing submitted
 *   b        OFF without hold: `er nolens`; otherwise `ok` or `er busy move` (§ 2, `b`: `er busy …`)
 *   z        `-`: the bench compiles sim/sensor_none.c, the unknown measurement (§ 2, `z`)
 *   x        `poweron <ms>`, the elapsed time truncated to the millisecond (§ 2, `x`; the bench passes phy_sim_now)
 *   t        the nine keys of § 5, in order, their values read from the snapshot (last_op: its form only)
 *   n w h u… p pl* pm* cm, `g`, `z`, `x`, `m`, `j` followed by anything else, any other lower-case or other line:
 *            `er nocap` (§ 2)
 *   DEBUG    `ok reset=poweron dropped=…`, then ` nvs=ok|erased|er`, ending with the heap of sim/stacks_sim.c,
 *            ` heap_free=200000 heap_min=150000` (§ 3); `DEBUG…`: `er nocap`
 *   LOG      one word, ON, ALL or OFF, case-insensitive, between blanks: `ok log=<0|1> all=<0|1>`; otherwise
 *            `er range LOG ON|ALL|OFF` (§ 3)
 *   CUSTOM   READ, or WRITE and two digits from 0 to 2, case-insensitive, between blanks: READY, `er nocap custom`,
 *            `er busy`, `er link desync`, `er refused`, `er link bus`, or the deferred reply: `ok` and 16 bytes ` HH`, or
 *            `er link timeout|framing|aborted|bus`, `er refused`, `er busy`; elsewhere the state (other); otherwise
 *            `er range CUSTOM READ|WRITE <0-2><0-2>` (§ 3.1)
 *   other upper case: `er nocap` (§ 3)
 *   :GP# :GN#  4 upper-case hex digits and `#`, no line terminator; :GP# the position if position_valid (§ 4)
 *   :GI#     `01#` if `e` would return `y`, `00#` otherwise; :GV# `10`; :GT# `0000#` (the unknown measurement); :GC#
 *            `00#`; :GD# `02#`; :GH# `00#`; any other `:…` line: no reply (§ 4)
 *
 * The blanks between the words of LOG and CUSTOM, space or tab, are not written in PROTOCOL.md: the bench reads both as
 * blanks. LOG and CUSTOM themselves are upper case (dispatch on the first byte, § 1 rule 2); only their arguments are
 * case-insensitive (§ 3.1, "CUSTOM read").
 *
 * Admission (the B4 checks): a read submits nothing; a command the HOST layer admits itself (f…, m<n>, a…, js, jx, jg,
 * CUSTOM) submits nothing outside READY, and in READY, with a readable text, submits the command of its line, the reply
 * following its first ack (ACK_ACCEPTED: `ok` or the deferred reply; ACK_REJECTED: `er …`). The session serves these
 * commands only in READY (bsk_session.h, bsk_session_command): a line submitted outside READY, or refused for its state
 * in READY, would be the HOST layer and SESSION disagreeing on what the line may do.
 *
 * The bounds of the deferred replies (bsk_host.h, bsk_host_later; PROTOCOL.md § 2 row q, § 3.1), in virtual time since
 * the line, injected step delays removed, plus one 1 ms tick (the loop of main.c serves the line at the step following
 * its deadline):
 *   q        the 0x04 of the current pair, at most 1.5 ms after submission: 2.5 ms;
 *   CUSTOM   the request held until the 0x04 (1.5 ms), then its reply or its deadline, 1 s (PROTOCOL.md § 3.1):
 *            1002.5 ms;
 *   js, jx   BSK_STORE_WRITE_MS, 2 s (bsk_store.h; PROTOCOL.md § 2, "at most 2 s after the line"): 2001 ms.
 * Leaving READY ends each of them earlier. */
#include "rogue_host.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "bsk_host.h"

/* ─────────────────────────── the framing ─────────────────────────── */

bool frame_byte(framer_t *c, uint8_t o, char *line)
{
    if (o == '\r') return false;                                   /* host_usb.c, rx_task: `\r` ignored */
    if (c->n == 0 && !c->discard) {
        if (o == ' ' || o == '\t' || o == '\n') return false;      /* leading blanks skipped */
        c->moon = o == ':';
    }
    if ((c->moon && o == '#') || (!c->moon && o == '\n')) {
        bool delivered = !c->discard && c->n > 0;
        if (delivered) {
            memcpy(line, c->l, c->n);
            line[c->n] = '\0';
        }
        c->discard = false;
        c->n = 0;
        return delivered;
    }
    if (c->moon && o == '\n') {                                    /* orphan `:` */
        c->n = 0;
        c->discard = false;
        return false;
    }
    if (c->discard) return false;
    if (o == 0) {                                                  /* a NUL: the line is discarded */
        c->discard = true;
        c->n = 0;
        return false;
    }
    if (c->n < RHOST_LINE_MAX) c->l[c->n++] = (char)o;
    else {                                                         /* too long: discarded */
        c->discard = true;
        c->n = 0;
    }
    return false;
}

/* ─────────────────────────── the families ─────────────────────────── */

const char *const RHOST_FAM[F_N] = {
    [F_V] = "v", [F_F] = "f", [F_FN] = "f…", [F_M] = "m<n>", [F_R] = "r", [F_E] = "e", [F_G] = "g", [F_A] = "a",
    [F_AX] = "a…", [F_D] = "d", [F_S] = "s…", [F_C] = "c", [F_O] = "o", [F_L] = "l", [F_J] = "j", [F_JS] = "js",
    [F_JX] = "jx", [F_JG] = "jg", [F_I] = "i", [F_K] = "k", [F_KN] = "k…", [F_Q] = "q", [F_P0] = "p0", [F_P1] = "p1",
    [F_B] = "b", [F_Z] = "z", [F_X] = "x", [F_T] = "t", [F_NOCAP] = "unknown", [F_DEBUG] = "DEBUG", [F_LOG] = "LOG",
    [F_CUSTOM] = "CUSTOM", [F_CUSTOM_BAD] = "malformed CUSTOM", [F_UPPER] = "unknown uppercase", [F_ML_GP] = ":GP#",
    [F_ML_GN] = ":GN#", [F_ML_GI] = ":GI#", [F_ML_GV] = ":GV#", [F_ML_GT] = ":GT#", [F_ML_GC] = ":GC#",
    [F_ML_GD] = ":GD#", [F_ML_GH] = ":GH#", [F_ML_SN] = ":SN…#", [F_ML_FG] = ":FG#", [F_ML_FQ] = ":FQ#",
    [F_ML_MUTE] = ":…# silent",
};

static bool blank(char c) { return c == ' ' || c == '\t'; }

/* `l` starts with the word `w`, followed by the end or a blank. */
static bool head_word(const char *l, const char *w)
{
    size_t n = strlen(w);
    return !strncmp(l, w, n) && (!l[n] || blank(l[n]));
}

/* The `n`-byte word at `p` is `ref` (upper case), ASCII case-insensitive. */
static bool nocase_eq(const char *p, size_t n, const char *ref)
{
    if (strlen(ref) != n) return false;
    for (size_t i = 0; i < n; i++) {
        char c = p[i];
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        if (c != ref[i]) return false;
    }
    return true;
}

/* The blank-separated words of `a`, at most `max`; returns their count (max + 1 if there are more). */
static int words(const char *a, const char **t, size_t *n, int max)
{
    int k = 0;
    for (;;) {
        while (blank(*a)) a++;
        if (!*a) return k;
        if (k == max) return max + 1;
        t[k] = a;
        for (n[k] = 0; a[n[k]] && !blank(a[n[k]]); n[k]++) {}
        a += n[k];
        k++;
    }
}

int rhost_log(const char *l)
{
    const char *t[1];
    size_t n[1];
    if (!head_word(l, "LOG") || words(l + 3, t, n, 1) != 1) return -1;
    if (nocase_eq(t[0], n[0], "ON")) return 1;
    if (nocase_eq(t[0], n[0], "ALL")) return 2;
    if (nocase_eq(t[0], n[0], "OFF")) return 0;
    return -1;
}

/* Well-formed CUSTOM: READ (returns -2), or WRITE <h><b>, h and b from 0 to 2 (returns h << 4 | b); -1 otherwise. */
static int custom_arg(const char *l)
{
    const char *t[2];
    size_t n[2];
    int k;
    if (!head_word(l, "CUSTOM")) return -1;
    k = words(l + 6, t, n, 2);
    if (k == 1 && nocase_eq(t[0], n[0], "READ")) return -2;
    if (k == 2 && nocase_eq(t[0], n[0], "WRITE") && n[1] == 2 && t[1][0] >= '0' && t[1][0] <= '2' && t[1][1] >= '0' &&
        t[1][1] <= '2')
        return (t[1][0] - '0') << 4 | (t[1][1] - '0');
    return -1;
}

int rhost_custom_write(const char *l)
{
    int a = custom_arg(l);
    return a >= 0 ? 0x30 + a : -1;
}

rhost_fam_t rhost_family(const char *l)
{
    if (l[0] == ':') {
        static const char *const G[] = {"GP", "GN", "GI", "GV", "GT", "GC", "GD", "GH"};
        static const rhost_fam_t FG[] = {F_ML_GP, F_ML_GN, F_ML_GI, F_ML_GV, F_ML_GT, F_ML_GC, F_ML_GD, F_ML_GH};
        for (size_t i = 0; i < sizeof G / sizeof G[0]; i++)
            if (!strcmp(l + 1, G[i])) return FG[i];
        if (!strncmp(l + 1, "SN", 2)) return F_ML_SN;
        if (!strcmp(l + 1, "FG")) return F_ML_FG;
        if (!strcmp(l + 1, "FQ")) return F_ML_FQ;
        return F_ML_MUTE;
    }
    if (l[0] >= 'A' && l[0] <= 'Z') {
        if (!strcmp(l, "DEBUG")) return F_DEBUG;
        if (head_word(l, "LOG")) return F_LOG;
        if (head_word(l, "CUSTOM")) return custom_arg(l) == -1 ? F_CUSTOM_BAD : F_CUSTOM;
        return F_UPPER;
    }
    switch (l[0]) {
    case 'v': return l[1] ? F_NOCAP : F_V;
    case 'f': return l[1] ? F_FN : F_F;
    case 'm': return l[1] >= '0' && l[1] <= '9' ? F_M : F_NOCAP;
    case 'r': return l[1] ? F_NOCAP : F_R;
    case 'e': return l[1] ? F_NOCAP : F_E;
    case 'g': return l[1] ? F_NOCAP : F_G;
    case 'a': return l[1] ? F_AX : F_A;
    case 'd': return l[1] ? F_NOCAP : F_D;
    case 's': return F_S;
    case 'c': return l[1] ? F_NOCAP : F_C;
    case 'o': return l[1] ? F_NOCAP : F_O;
    case 'l': return l[1] ? F_NOCAP : F_L;
    case 'i': return l[1] ? F_NOCAP : F_I;
    case 'k': return l[1] ? F_KN : F_K;
    case 'q': return l[1] ? F_NOCAP : F_Q;
    case 'b': return l[1] ? F_NOCAP : F_B;
    case 'z': return l[1] ? F_NOCAP : F_Z;
    case 'x': return l[1] ? F_NOCAP : F_X;
    case 't': return l[1] ? F_NOCAP : F_T;
    case 'j':
        if (!l[1]) return F_J;
        if (!strcmp(l, "js")) return F_JS;
        if (!strcmp(l, "jx")) return F_JX;
        if (!strcmp(l, "jg")) return F_JG;
        return F_NOCAP;
    case 'p':
        if (!strcmp(l, "p0")) return F_P0;
        if (!strcmp(l, "p1")) return F_P1;
        return F_NOCAP;
    default: return F_NOCAP;
    }
}

bool rhost_deferrable(rhost_fam_t f) { return f == F_CUSTOM || f == F_Q || f == F_JS || f == F_JX; }

uint64_t rhost_bound_us(rhost_fam_t f)
{
    if (f == F_Q) return 2500u;
    if (f == F_CUSTOM) return 1002500u;
    if (f == F_JS || f == F_JX) return 2001000u;
    return 0;
}

/* ─────────────────────────── the judgement ─────────────────────────── */

/* Digits only, at least one; their value, saturating above 65535 (to compare with 65535 and 100). */
static bool digits(const char *s, uint32_t *v)
{
    if (!*s) return false;
    for (*v = 0; *s; s++) {
        if (*s < '0' || *s > '9') return false;
        if (*v <= 0xFFFFF) *v = *v * 10 + (uint32_t)(*s - '0');
    }
    return true;
}

/* `<d+>.<d>` (an aperture, `o`); `<d+>.<d>-<d+>` (the range, `a`); four upper-case hex digits and `#`. */
static const char *int_of(const char *s)
{
    if (*s < '0' || *s > '9') return NULL;
    while (*s >= '0' && *s <= '9') s++;
    return s;
}
static const char *fnum_of(const char *s)
{
    s = int_of(s);
    if (!s || *s != '.' || s[1] < '0' || s[1] > '9') return NULL;
    return s + 2;
}
static bool fnum(const char *s) { s = fnum_of(s); return s && !*s; }
static bool range_a(const char *s)
{
    s = fnum_of(s);
    if (!s || *s != '-') return false;
    s = int_of(s + 1);
    return s && !*s;
}
static bool hex4(const char *s)
{
    for (int i = 0; i < 4; i++)
        if (!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'A' && s[i] <= 'F'))) return false;
    return s[4] == '#' && !s[5];
}
static bool number(const char *s) { s = int_of(s); return s && !*s; }
static bool is_token(const char *s)
{
    if (!*s) return false;
    for (; *s; s++)
        if (!((*s >= 'a' && *s <= 'z') || *s == '_')) return false;
    return true;
}

static bool eq(const char *a, const char *b) { return !strcmp(a, b); }

static bool sequence(uint8_t e)
{
    return e == SESSION_POWERING || e == SESSION_IDENTIFYING || e == SESSION_HOMING || e == SESSION_RESTORING ||
           e == SESSION_RECOVERING;
}

static const char *state_core(uint8_t e) { return e == SESSION_OFF ? "nc" : e == SESSION_FAULT ? "er fault" : "er busy boot"; }
static const char *state_other(uint8_t e) { return e == SESSION_OFF ? "er nolens" : e == SESSION_FAULT ? "er fault" : "er busy boot"; }

/* `o`, `i`, `j`: served in READY, and in FAULT once the identity is established; otherwise `er nolens` (OFF, FAULT
 * without identity) or `er busy boot`. */
static bool is_identified(const bsk_status_t *st) { return st->lens_name[0] || st->lens_id_product; }
static bool read_served(const bsk_status_t *st)
{
    return st->session_state == SESSION_READY || (st->session_state == SESSION_FAULT && is_identified(st));
}
static const char *read_refusal(uint8_t e) { return sequence(e) ? "er busy boot" : "er nolens"; }

static bool e_yes(const bsk_status_t *st)
{
    return st->session_state == SESSION_READY ? st->moving : sequence(st->session_state);
}

static const char *state_name(uint8_t e)
{
    static const char *const N[] = {"off", "powering", "identifying", "homing", "restoring", "ready", "recovering", "fault"};
    return e < 8 ? N[e] : "?";
}

/* The lines of the frozen set (PROTOCOL.md § 1 rule 4): those starting with f r e a d s c, and m<n>. */
static bool frozen(const char *l) { return strchr("freadsc", l[0]) != NULL || (l[0] == 'm' && l[1] >= '0' && l[1] <= '9'); }

/* The judged line and reply, readable in a message: a byte outside 0x20..0x7E, or `\\`, written \\xHH; at most 60
 * source bytes. */
static char lv[256], rv[256];
static void printable(const char *s, char *o, size_t cap)
{
    size_t k = 0;
    for (size_t i = 0; s[i] && i < 60 && k + 5 < cap; i++) {
        unsigned char c = (unsigned char)s[i];
        k += (size_t)snprintf(o + k, cap - k, c < 0x20 || c > 0x7E || c == '\\' ? "\\x%02X" : "%c", c);
    }
    o[k] = '\0';
}

const char *rhost_vis(const char *s)
{
    static char b[256];
    printable(s, b, sizeof b);
    return b;
}

static bool fail_verdict(rhost_verdict_t *v, int k, const char *fmt, ...) __attribute__((format(printf, 3, 4)));

static bool fail_verdict(rhost_verdict_t *v, int k, const char *fmt, ...)
{
    va_list ap;
    if (v->k >= 0) return true;
    v->k = k;
    va_start(ap, fmt);
    vsnprintf(v->why, sizeof v->why, fmt, ap);
    va_end(ap);
    return true;
}

/* The reply is one of the strings of the NULL-terminated list. */
static bool among(const char *rep, const char *const *l)
{
    for (; *l; l++)
        if (eq(rep, *l)) return true;
    return false;
}

/* `er link <token>`. */
static bool er_link(const char *rep) { return !strncmp(rep, "er link ", 8) && is_token(rep + 8); }

/* `t` (PROTOCOL.md § 5): the nine keys in order, the values read from the snapshot, last_op its form. */
static bool t_line_ok(const char *rep, const bsk_status_t *st, char *why, size_t cap)
{
    static const char *const K[] = {"ext", "present", "boot_state", "busy", "power_off", "last_op", "mf", "oss", "ring"};
    char b[400], want[9][40];
    char *v[9];
    unsigned i = 0;
    const char *tristate[3] = {"-", "0", "1"};                         /* BSK_UNKNOWN, BSK_NO, BSK_YES */
    snprintf(want[0], sizeof want[0], "1");
    snprintf(want[1], sizeof want[1], "%d", st->session_state != SESSION_OFF);
    snprintf(want[2], sizeof want[2], "%s", state_name(st->session_state));
    snprintf(want[3], sizeof want[3], "%s", sequence(st->session_state) ? "boot" : "-");
    snprintf(want[4], sizeof want[4], "%d", st->held);
    want[5][0] = '\0';
    snprintf(want[6], sizeof want[6], "%s", st->mf < 3 ? tristate[st->mf] : "?");
    snprintf(want[7], sizeof want[7], "%s", st->oss < 3 ? tristate[st->oss] : "?");
    snprintf(want[8], sizeof want[8], "%s", st->ring == RING_APERTURE ? "ap" : st->ring == RING_FOCUS ? "focus" : "-");
    if (strlen(rep) >= sizeof b) return snprintf(why, cap, "too long"), false;
    strcpy(b, rep);
    for (char *q = b; i < 9; i++) {
        size_t n = strlen(K[i]);
        if (strncmp(q, K[i], n) || q[n] != '=') return snprintf(why, cap, "key %s expected at %u", K[i], i + 1), false;
        v[i] = q + n + 1;
        q = strchr(v[i], ' ');
        if (i < 8 && !q) return snprintf(why, cap, "%u keys instead of 9", i + 1), false;
        if (q) *q++ = '\0';
        if (i == 8 && q) return snprintf(why, cap, "more than 9 keys"), false;
    }
    for (i = 0; i < 9; i++)
        if (i != 5 && strcmp(v[i], want[i]))
            return snprintf(why, cap, "%s=%.40s, expected %.39s", K[i], v[i], want[i]), false;
    if (!eq(v[5], "-:ok") && !eq(v[5], "boot:ok") &&
        !(!strncmp(v[5], "boot:er:\"", 9) && strlen(v[5]) > 10 && v[5][strlen(v[5]) - 1] == '"'))
        return snprintf(why, cap, "last_op=%s", v[5]), false;
    return true;
}

/* The command the line must submit (its op), and its arg when the bench knows it (`arg_known`). */
static bool expected_deposit(rhost_fam_t f, const char *l, const bsk_status_t *st, bsk_cmd_op_t *op, int32_t *arg, bool *arg_known)
{
    uint32_t v;
    *arg_known = false;
    switch (f) {
    case F_FN:
    case F_M: {
        bool rel = f == F_FN && (l[1] == '+' || l[1] == '-');
        *op = rel ? CMD_FOCUS_MOVE : CMD_FOCUS_GOTO;
        if (digits(l + 1 + rel, &v)) {
            *arg = rel && l[1] == '-' ? -(int32_t)v : (int32_t)v;
            *arg_known = true;
        }
        return true;
    }
    case F_AX: *op = CMD_APERTURE_SET; return true;
    case F_JS: *op = CMD_SET_MARK; *arg = BSK_MARK_HERE; *arg_known = true; return true;
    case F_JX: *op = CMD_CLEAR_MARK; return true;
    case F_JG: *op = CMD_FOCUS_GOTO; *arg = st->mark_position; *arg_known = true; return true;
    case F_CUSTOM: {
        int a = custom_arg(l);
        *op = CMD_LENS_CUSTOM;
        *arg = a == -2 ? -1 : a;
        *arg_known = true;
        return true;
    }
    case F_Q:
    case F_ML_FQ: *op = CMD_FOCUS_STOP; return true;
    case F_P0: *op = CMD_DETACH; return true;
    case F_P1: *op = CMD_ATTACH; return true;
    case F_B: *op = st->session_state == SESSION_FAULT ? CMD_CLEAR_FAULT : CMD_ATTACH; return true;
    case F_ML_FG: *op = CMD_FOCUS_GOTO; return true;
    default: return false;
    }
}

/* Admission (B4): `must_deposit`, the line submits its command; `may_deposit`, it may submit it (:FG#, no target);
 * otherwise it submits nothing. */
static void admission(rhost_verdict_t *v, const rhost_line_t *h, const char *l, bool must_deposit, bool may_deposit)
{
    bsk_cmd_op_t op = CMD_ATTACH;
    int32_t arg = 0;
    bool arg_known = false, deposits_one = expected_deposit(h->fam, l, &h->st, &op, &arg, &arg_known);
    if (h->deposits > 1) {
        fail_verdict(v, HV_B4, "'%s' (%s): %u commands deposited", lv, state_name(h->st.session_state), h->deposits);
        return;
    }
    if (!h->deposits) {
        if (must_deposit)
            fail_verdict(v, HV_B4, "'%s' in %s: nothing deposited, the session would have received it (served in READY)", lv,
                         state_name(h->st.session_state));
        return;
    }
    if (!must_deposit && !may_deposit) {
        fail_verdict(v, HV_B4, "'%s' in %s: command %d deposited, %s", lv, state_name(h->st.session_state), (int)h->cmd.op,
                     deposits_one ? "outside READY or for a text that HOST refuses itself" : "a read deposits nothing");
        return;
    }
    if (deposits_one && (h->cmd.op != op || (arg_known && h->cmd.arg != arg)))
        fail_verdict(v, HV_B4, "'%s': deposited op %d arg %ld, expected op %d%s%ld", lv, (int)h->cmd.op, (long)h->cmd.arg, (int)op,
                     arg_known ? " arg " : " (any arg) ", arg_known ? (long)arg : 0L);
}

/* The first ack of the submitted command and the immediate reply: ACK_ACCEPTED -> `acc` (or the deferred reply);
 * ACK_REJECTED -> an `er` reply (B4: the HOST layer's reply does not contradict CMD's decision). */
static void agrees(rhost_verdict_t *v, const rhost_line_t *h, const char *rep, bool later,
                   const char *const *acc)
{
    if (!h->deposits || !h->first_seen) return;
    if (h->first.result == ACK_ACCEPTED) {
        if (!later && !among(rep, acc))
            fail_verdict(v, HV_B4, "'%s' accepted by the session (ACK_ACCEPTED), replies '%s'", lv, rv);
    } else if (later || strncmp(rep, "er", 2)) {
        fail_verdict(v, HV_B4, "'%s' refused by the session (%d, reason %d), replies '%s'", lv, (int)h->first.result,
                     (int)h->first.reason, later ? "(deferred)" : rv);
    }
}

void rhost_judge(rhost_verdict_t *v, rhost_model_t *m, const rhost_line_t *h, const char *l, const char *rep,
                 const char *end, bool later, bool is_final)
{
    static const char *const OK[] = {"ok", NULL};
    const bsk_status_t *st = &h->st;
    const uint8_t e = st->session_state;
    const bool ready = e == SESSION_READY;
    const bool moon = l[0] == ':';
    const bool getter = h->fam >= F_ML_GP && h->fam <= F_ML_GH;
    char w[160];
    size_t n;
    v->k = -1;
    printable(l, lv, sizeof lv);
    printable(rep, rv, sizeof rv);
#define FAIL_RETURN(...) do { fail_verdict(v, __VA_ARGS__); return; } while (0)

    /* ── the terminator (PROTOCOL.md § 1 rules 1 and 2, § 4; bsk_host.h) ── */
    if (later) {
        if (!rhost_deferrable(h->fam)) fail_verdict(v, HV_END, "'%s': BSK_HOST_LATER for a line that waits for nothing", lv);
        else if (!h->deposits || !h->first_seen || h->first.result != ACK_ACCEPTED)
            fail_verdict(v, HV_B4, "'%s': the reply waits for a command the session did not accept", lv);
        return;
    }
    if (is_final) {
        if (!end || strcmp(end, "\n")) FAIL_RETURN(HV_END, "'%s': the deferred reply ended without `\\n`", lv);
    } else if (moon) {
        if (getter && (!end || *end))
            FAIL_RETURN(HV_END, "'%s': %s, expected the reply without line end", lv, end ? "an end" : "no reply");
        if (!getter && end) FAIL_RETURN(HV_END, "'%s': a reply '%s', expected none", lv, rv);
    } else if (!end || strcmp(end, "\n")) {
        FAIL_RETURN(HV_END, "'%s': %s, expected a line ended by `\\n`", lv, end ? "another end" : "no reply");
    }

    /* ── what the line submits (B4, admission at the head of this file) ── */
    if (!is_final) {
        switch (h->fam) {
        case F_FN:
        case F_M: {
            uint32_t x;
            bool rel = h->fam == F_FN && (l[1] == '+' || l[1] == '-'), printable = digits(l + 1 + rel, &x);
            int64_t c = rel ? (int64_t)st->focus_position + (l[1] == '-' ? -(int64_t)x : (int64_t)x) : 0;
            bool text_ok = printable && x <= 0xFFFF && !(rel && st->position_valid && (c < 0 || c > 0xFFFF));
            admission(v, h, l, ready && text_ok, false);
            break;
        }
        case F_AX:
            admission(v, h, l, false, ready && (st->capabilities & CAP_APERTURE));   /* the text: judged by the HOST layer (strtod) */
            if (h->deposits == 0 && ready && (eq(rep, "ok") || eq(rep, "er busy")))
                fail_verdict(v, HV_B4, "'%s': '%s' with nothing deposited", lv, rv);
            break;
        case F_JS:
        case F_JX: admission(v, h, l, ready, false); break;
        case F_JG: admission(v, h, l, ready && st->mark_valid, false); break;
        case F_CUSTOM: admission(v, h, l, ready, false); break;
        case F_Q:
        case F_P0:
        case F_ML_FQ: admission(v, h, l, true, false); break;
        case F_P1: admission(v, h, l, e == SESSION_OFF || e == SESSION_FAULT, false); break;
        case F_B: admission(v, h, l, !(e == SESSION_OFF && !st->held), false); break;
        case F_ML_FG: admission(v, h, l, false, true); break;
        default: admission(v, h, l, false, false); break;
        }
        if (v->k >= 0) return;
    }
    if (!end) return;                                              /* nothing written */

    /* ── the written reply (PROTOCOL.md § 1 rules 1, 4 and 5; bsk_host.h) ── */
    n = strlen(rep);
    if (n >= BSK_HOST_REPLY_MAX - 1)
        FAIL_RETURN(HV_BUFFER, "'%s': a reply of %zu bytes, the buffer full", lv, n);
    for (size_t i = 0; i < n; i++)
        if ((unsigned char)rep[i] < 0x20 || rep[i] == 0x7F)
            FAIL_RETURN(HV_LINE, "'%s': byte %02X in the reply '%s'", lv, (unsigned char)rep[i], rv);
    if (frozen(l) && n > 15) FAIL_RETURN(HV_LENGTH, "'%s': '%s', %zu characters", lv, rv, n);
    if (!strncmp(rep, "er", 2) && strstr(rep, "ok") && h->fam != F_I)
        FAIL_RETURN(HV_OK, "'%s': '%s'", lv, rv);

    /* ── the form, command by command (at the head of this file) ── */
#define FORM(cond, ...) do { if (!(cond)) FAIL_RETURN(HV_FORM, __VA_ARGS__); } while (0)
#define EXPECT(s) FORM(eq(rep, (s)), "'%s' in %s: '%s', expected '%s'", lv, state_name(e), rv, (s))
#define AMONG(...) do { static const char *const L_[] = {__VA_ARGS__, NULL}; \
        FORM(among(rep, L_), "'%s' in %s: '%s', not in the list of PROTOCOL.md", lv, state_name(e), rv); } while (0)
    switch (h->fam) {
    case F_V: EXPECT(RHOST_VERSION); break;
    case F_F:
        if (!ready) { EXPECT(state_core(e)); break; }
        if (number(rep) && !st->position_valid) FAIL_RETURN(HV_P4, "f: '%s' without valid position", rv);
        if (!st->position_valid) { EXPECT("er link pos"); break; }
        snprintf(w, sizeof w, "%ld", (long)st->focus_position);
        EXPECT(w);
        break;
    case F_FN:
    case F_M: {
        uint32_t x;
        bool rel = h->fam == F_FN && (l[1] == '+' || l[1] == '-');
        int64_t c;
        if (!ready) { EXPECT(state_core(e)); break; }
        if (!digits(l + 1 + rel, &x)) { EXPECT("er range num"); break; }
        c = (int64_t)st->focus_position + (l[1] == '-' ? -(int64_t)x : (int64_t)x);
        if (x > 0xFFFF || (rel && st->position_valid && (c < 0 || c > 0xFFFF))) { EXPECT("er range 65535"); break; }
        AMONG("ok", "er busy", "er range limits");
        agrees(v, h, rep, false, OK);
        break;
    }
    case F_R:
        if (!ready) { EXPECT(state_core(e)); break; }
        if (!st->limits_valid) {
            if (strchr(rep, '-') && rep[0] >= '0' && rep[0] <= '9')
                FAIL_RETURN(HV_P4, "r: '%s' without valid bounds", rv);
            EXPECT("er link limits");
            break;
        }
        snprintf(w, sizeof w, "%ld-%ld", (long)st->focus_min, (long)st->focus_max);
        EXPECT(w);
        break;
    case F_E: EXPECT(e_yes(st) ? "y" : "n"); break;
    case F_G: AMONG("ok", "aborted", "stall", "unconfirmed", "-"); break;
    case F_A:
        if (!ready) { EXPECT(state_core(e)); break; }
        if (range_a(rep) && !(st->capabilities & CAP_APERTURE))
            FAIL_RETURN(HV_P4, "a: '%s' without CAP_APERTURE", rv);
        if (!(st->capabilities & CAP_APERTURE)) { EXPECT("er nocap ap"); break; }
        FORM(range_a(rep), "a: '%s', expected <f>-<f>", rv);
        break;
    case F_AX:
        if (!ready) { EXPECT(state_core(e)); break; }
        if (!(st->capabilities & CAP_APERTURE)) { EXPECT("er nocap ap"); break; }
        AMONG("ok", "er range ap", "er range num", "er busy", "er nocap ap");
        agrees(v, h, rep, false, OK);
        break;
    case F_D: EXPECT(ready ? "-" : state_core(e)); break;
    case F_S: EXPECT("ok"); break;
    case F_C: EXPECT(ready ? "ok" : state_core(e)); break;
    case F_O:
        if (!read_served(st)) { EXPECT(read_refusal(e)); break; }
        if (fnum(rep) && !st->aperture_current)
            FAIL_RETURN(HV_P4, "o: '%s', aperture %04X, cap %lX", rv, st->aperture_current,
                                (unsigned long)st->capabilities);
        if (!(st->capabilities & CAP_APERTURE)) { EXPECT("er nocap ap"); break; }
        if (!st->aperture_current) { EXPECT("er link aperture"); break; }
        FORM(fnum(rep), "o: '%s', expected <f>", rv);
        break;
    case F_L: EXPECT("er nocap focal"); break;
    case F_J:
        if (!read_served(st)) { EXPECT(read_refusal(e)); break; }
        if (!st->mark_valid) { EXPECT("-"); break; }
        snprintf(w, sizeof w, "%ld", (long)st->mark_position);
        EXPECT(w);
        break;
    case F_JS:
    case F_JX:
        if (is_final) { AMONG("ok", "er store"); break; }
        if (!ready) { EXPECT(state_other(e)); break; }
        AMONG("ok", "er store", "er busy", "er range limits", "er nocap");
        {
            static const char *const ACC[] = {"ok", "er store", NULL};
            agrees(v, h, rep, false, ACC);
        }
        break;
    case F_JG:
        if (!ready) { EXPECT(state_other(e)); break; }
        if (!st->mark_valid) { EXPECT("er range nomark"); break; }
        AMONG("ok", "er busy", "er range limits");
        agrees(v, h, rep, false, OK);
        break;
    case F_I:
        if (!read_served(st)) { EXPECT(read_refusal(e)); break; }
        if (st->lens_name[0]) { EXPECT(st->lens_name); break; }
        if (!st->lens_id_product) { EXPECT("-"); break; }
        snprintf(w, sizeof w, "#%lu", (unsigned long)st->lens_id_product);
        FORM(eq(rep, w) || (rep[0] && rep[0] != '#' && !strchr(rep, '"') && !eq(rep, "-")),
             "i: '%s', expected a name or %s", rv, w);
        break;
    case F_K:
        snprintf(w, sizeof w, "%u", m->ceiling);
        EXPECT(w);
        break;
    case F_KN: {
        uint32_t x;
        if (digits(l + 1, &x) && x <= 100) {
            EXPECT("ok");
            m->ceiling = x;
        } else {
            EXPECT("er range 0 100");
        }
        break;
    }
    case F_Q:
        if (is_final) {
            FORM(eq(rep, "ok") || eq(rep, "er busy") || er_link(rep), "q (deferred): '%s'", rv);
            break;
        }
        if (e == SESSION_HOMING) { EXPECT("er busy home"); break; }
        if (e == SESSION_IDENTIFYING) { AMONG("ok", "er busy home"); break; }
        if (e != SESSION_READY && e != SESSION_RESTORING) { EXPECT("ok"); break; }
        FORM(eq(rep, "ok") || eq(rep, "er busy") || er_link(rep), "q in %s: '%s'", state_name(e), rv);
        if (h->first_seen && h->first.result == ACK_REJECTED)
            fail_verdict(v, HV_B4, "q in %s refused by the session (reason %d), outside a homing", state_name(e), (int)h->first.reason);
        break;
    case F_P0:
        if (sequence(e)) { EXPECT("er busy boot"); break; }
        AMONG("ok", "er busy");
        agrees(v, h, rep, false, OK);
        break;
    case F_P1:
        if (e != SESSION_OFF && e != SESSION_FAULT) { EXPECT("ok"); break; }
        AMONG("ok", "er busy");
        agrees(v, h, rep, false, OK);
        break;
    case F_B:
        if (e == SESSION_OFF && !st->held) { EXPECT("er nolens"); break; }
        AMONG("ok", "er busy move");
        agrees(v, h, rep, false, OK);
        break;
    case F_Z: EXPECT("-"); break;
    case F_X:
        snprintf(w, sizeof w, "poweron %llu", (unsigned long long)(h->now_us / 1000u));
        EXPECT(w);
        break;
    case F_T: {
        char pq[120];
        FORM(t_line_ok(rep, st, pq, sizeof pq), "t: %s, '%s'", pq, rv);
        break;
    }
    case F_NOCAP:
    case F_UPPER: EXPECT("er nocap"); break;
    case F_DEBUG: {
        const char *nv = strstr(rep, " nvs=");
        FORM(!strncmp(rep, "ok reset=poweron dropped=", 25) && nv &&
                 (eq(nv, " nvs=ok heap_free=200000 heap_min=150000") || eq(nv, " nvs=erased heap_free=200000 heap_min=150000") ||
                  eq(nv, " nvs=er heap_free=200000 heap_min=150000")),
             "DEBUG: '%s'", rv);
        break;
    }
    case F_LOG: {
        int mode = rhost_log(l);
        if (mode < 0) { EXPECT("er range LOG ON|ALL|OFF"); break; }
        snprintf(w, sizeof w, "ok log=%d all=%d", mode != 0, mode == 2);
        m->journal = mode;
        EXPECT(w);
        break;
    }
    case F_CUSTOM_BAD: EXPECT("er range CUSTOM READ|WRITE <0-2><0-2>"); break;
    case F_CUSTOM:
        if (is_final) {
            bool has_data = n == 2 + 16 * 3 && !strncmp(rep, "ok", 2);
            for (size_t i = 2; has_data && i < n; i += 3)
                has_data = rep[i] == ' ' && isxdigit((unsigned char)rep[i + 1]) && isxdigit((unsigned char)rep[i + 2]) &&
                          !islower((unsigned char)rep[i + 1]) && !islower((unsigned char)rep[i + 2]);
            if (!has_data) AMONG("er link timeout", "er link framing", "er link aborted", "er link bus", "er refused", "er busy");
            break;
        }
        if (!ready) { EXPECT(state_other(e)); break; }
        AMONG("er nocap custom", "er busy", "er link desync", "er refused", "er link bus");
        agrees(v, h, rep, false, OK);
        break;
    case F_ML_GP:
        FORM(hex4(rep), ":GP#: '%s'", rv);
        if (st->position_valid) {
            snprintf(w, sizeof w, "%04X#", (unsigned)(st->focus_position & 0xFFFF));
            EXPECT(w);
        }
        break;
    case F_ML_GN: FORM(hex4(rep), ":GN#: '%s'", rv); break;
    case F_ML_GT: EXPECT("0000#"); break;
    case F_ML_GI: EXPECT(e_yes(st) ? "01#" : "00#"); break;
    case F_ML_GV: EXPECT("10"); break;
    case F_ML_GC: EXPECT("00#"); break;
    case F_ML_GD: EXPECT("02#"); break;
    case F_ML_GH: EXPECT("00#"); break;
    default: break;
    }
#undef FORM
#undef EXPECT
#undef AMONG
#undef FAIL_RETURN
}

/* ─────────────────────────── the generator ─────────────────────────── */

static const char *pick(fz_rng_t *r, const char *const *t, size_t n) { return t[fz_below(r, (uint32_t)n)]; }
#define PICK(t) pick(r, t, sizeof t / sizeof t[0])

/* A number at the limits: of 0..65535 and beyond, the limits of the 135 (13723..30988, narrowed to 13878..30983),
 * surplus digits, and what is not a number. */
static const char *const NUMBERS[] = {
    "0", "1", "5", "9", "10", "100", "101", "255", "256", "1000", "13723", "13877", "13878", "13879", "14620", "16384",
    "20000", "25000", "30982", "30983", "30984", "30988", "32767", "32768", "65534", "65535", "65536", "70000", "99999",
    "100000", "999999", "4294967295", "4294967296", "18446744073709551616", "00000", "065535", "0000000000000000016384",
    "", "x", "1x", "1 ", " 1", "1.5", "0x10", "-", "+", "1e3", "+5", "-5",
};
static const char *const FNUM[] = {"1.8", "1.83", "1.75", "1.85", "2", "2.8", "4", "5.6", "8", "11", "16", "22", "22.05",
                                   "22.1", "0.5", "256", "0", "-1", "+1", "-0.3", "+0.3", "+100", "-100", "nan", "inf",
                                   "-inf", "1e308", "1e-308", ".5", "5.", "0x1p3", "1,8", "", "+", "-", " ", "5.6x"};
static const char *const SUFFIXES[] = {"", "", "", "", " ", "x", "m", "0", "1", "\t", "+", "s"};
static const char *const SIMPLE[] = {"v", "f", "r", "e", "g", "a", "d", "c", "o", "l", "i", "n", "w", "h", "z", "x",
                                     "t", "u", "ux", "uf", "ua", "j", "js", "jx", "jg", "jz", "jss", "q", "p", "p0", "p1",
                                     "p2", "pl0", "pl1", "pm0", "pm1", "b", "cm", "ms", "mx", "mg", "m", "k", "s", "y", "0",
                                     "!", "~", "\x7f", "\x80", "\xff", "é"};
static const char *const WORDS_LOG[] = {"ON", "ALL", "OFF", "on", "All", "oFf", "ONN", "", "ON OFF", "1", "O N"};
static const char *const WORDS_CUSTOM[] = {"READ", "read", "Read", "WRITE 10", "WRITE 00", "WRITE 22", "WRITE 21",
                                           "write 12", "WRITE 3", "WRITE 1", "WRITE 100", "WRITE 23", "WRITE 30", "WRITE 1a",
                                           "WRITE", "", "READ 1", "WRITE  01", "WRITE\t20", "READX"};
static const char *const BLANKS[] = {" ", " ", " ", "\t", "  ", " \t ", ""};
static const char *const ENDS[] = {"", "", "", " ", "\t", " x", "  "};
static const char *const UPPER[] = {"DEBUG", "DEBUG ", "DEBUGX", "DEBUG x", "Debug", "X", "HELP", "OK", "ERR", "LOGON",
                                    "CUSTOMREAD", "L", "D"};
static const char *const MOON[] = {"GP", "GN", "GI", "GV", "GT", "GC", "GD", "GH", "FG", "FQ", "SP", "SD", "SH", "SF",
                                   "SC", "PO", "C", "+", "-", "", "G", "GPX", "GP ", "gp", "FG ", "S"};
static const char *const HEX[] = {"0000", "FFFF", "10000", "3E80", "3e80", "", "zz", "-1", "+10", "0x10", " 3E80",
                                  "  ", "5000", "6000", "4000", "FFFFFFFFFFFFFFFFFF", "35A6"};

static size_t append(uint8_t *b, size_t n, size_t cap, const char *s)
{
    size_t k = strlen(s);
    if (n + k > cap) k = cap - n;
    memcpy(b + n, s, k);
    return n + k;
}

size_t rhost_bytes(fz_rng_t *r, uint8_t *b, size_t cap)
{
    size_t n = 0;
    uint32_t q = fz_below(r, 100);
    bool moon = false;
    if (q < 18) {                                                  /* arbitrary bytes, cut by the framing */
        static const uint8_t SPEC[] = {0, '\n', '\r', '#', ':', ' ', '\t', 0x7F, 0x80, 0xFF, 'A', 'f', '1', 'j', 'q'};
        uint32_t k = fz_chance(r, 7, 8) ? 1 + fz_below(r, 40) : 1 + fz_below(r, 300);
        for (uint32_t i = 0; i < k && n < cap; i++)
            b[n++] = fz_chance(r, 1, 3) ? SPEC[fz_below(r, sizeof SPEC)] : (uint8_t)fz_next(r);
        if (n < cap && fz_chance(r, 3, 4)) b[n++] = fz_chance(r, 1, 4) ? '#' : '\n';
        return n;
    }
    if (q < 21) {                                                  /* a line at the framing limits: 254 to 257 bytes */
        uint32_t k = 254 + fz_below(r, 4);
        b[n++] = fz_chance(r, 1, 2) ? 'f' : ':';
        moon = b[0] == ':';
        while (n < k && n < cap) b[n++] = moon ? 'G' : '0';
        if (n < cap) b[n++] = moon ? '#' : '\n';
        return n;
    }
    if (fz_chance(r, 1, 10)) n = append(b, n, cap, PICK(BLANKS));    /* leading blanks, skipped by the framing */
    if (q < 45) {                                                  /* the plain letters, and their suffixes */
        n = append(b, n, cap, PICK(SIMPLE));
        if (fz_chance(r, 1, 4)) n = append(b, n, cap, PICK(SUFFIXES));
    } else if (q < 60) {                                           /* f, m, and their numbers */
        static const char *const P[] = {"f", "f", "f+", "f-", "m", "f++", "f+-", "f +", "m+", "m-"};
        n = append(b, n, cap, PICK(P));
        n = append(b, n, cap, PICK(NUMBERS));
    } else if (q < 66) {
        n = append(b, n, cap, "a");
        n = append(b, n, cap, PICK(FNUM));
    } else if (q < 70) {
        static const char *const P[] = {"k", "s"};
        n = append(b, n, cap, PICK(P));
        n = append(b, n, cap, PICK(NUMBERS));
    } else if (q < 77) {
        n = append(b, n, cap, fz_chance(r, 9, 10) ? "LOG" : "Log");
        n = append(b, n, cap, PICK(BLANKS));
        n = append(b, n, cap, PICK(WORDS_LOG));
        n = append(b, n, cap, PICK(ENDS));
    } else if (q < 84) {
        n = append(b, n, cap, "CUSTOM");
        n = append(b, n, cap, PICK(BLANKS));
        n = append(b, n, cap, PICK(WORDS_CUSTOM));
        n = append(b, n, cap, PICK(ENDS));
    } else if (q < 87) {
        n = append(b, n, cap, PICK(UPPER));
    } else {                                                       /* Moonlite */
        moon = true;
        n = append(b, n, cap, ":");
        if (fz_chance(r, 1, 4)) {
            n = append(b, n, cap, fz_chance(r, 1, 4) ? "SN " : "SN");
            n = append(b, n, cap, PICK(HEX));
        } else {
            n = append(b, n, cap, PICK(MOON));
        }
    }
    if (n < cap && fz_chance(r, 1, 12)) b[n++] = '\r';               /* removed by the framing */
    if (n < cap) b[n++] = moon && fz_chance(r, 15, 16) ? '#' : '\n';   /* a `:` ended by `\n`: orphan */
    return n;
}
