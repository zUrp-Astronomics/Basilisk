/* The rogue lens (rogue_lens.h): the adapter that wraps a fake lens, captures its transmissions under the bench's
 * rules, adds transmissions and forces LENS_CS. */
#include "rogue_lens.h"

#include <string.h>

#include "phy_common.h"

/* ─────────────────────────── the output, a single wire ─────────────────────────── */

static void put(rogue_t *f, uint64_t t, lens_sim_out_kind_t kind, uint8_t v)
{
    if (t < f->free) t = f->free;
    if (f->qn == ROGUE_Q) return;                   /* beyond, ignored, like phy_sim_lens_raw past its buffer */
    f->q[(f->qh + f->qn) % ROGUE_Q] = (lens_sim_out_t){t, kind, v};
    f->qn++;
    f->free = t;
}

/* LENS_CS towards the board: `force` overrides the mode; a level already sent out is not repeated. */
static void put_cs(rogue_t *f, uint64_t t, bool high, bool force)
{
    if (!force && ((f->cs_mode == ROGUE_CS_HIGH && !high) || (f->cs_mode == ROGUE_CS_LOW && high))) return;
    if (high == f->out_cs) return;
    f->out_cs = high;
    put(f, t, LENS_SIM_LENS_CS, high ? 1 : 0);
}

/* A whole transmission from `t`: LENS_CS raised (if `cs`), one byte every byte_us, LENS_CS dropped lens_cs_tail_us
 * after the last one, or before the last `late` ones. */
static void emit(rogue_t *f, uint64_t t, const uint8_t *b, size_t n, bool cs, size_t late)
{
    uint64_t by = lens_sim_byte_us(f->inner);
    if (late > n) late = n;
    if (t < f->free) t = f->free;
    if (cs) put_cs(f, t, true, false);
    for (size_t i = 0; i < n - late; i++) {
        t += by;
        put(f, t, LENS_SIM_BYTE, b[i]);
    }
    if (cs) {
        if (!late) t += lens_sim_lens_cs_tail_us(f->inner);
        put_cs(f, t, false, false);
    }
    for (size_t i = n - late; i < n; i++) {
        t += by;
        put(f, t, LENS_SIM_BYTE, b[i]);
    }
}

/* ─────────────────────────── a captured transmission ─────────────────────────── */

static void store(rogue_t *f, const uint8_t *b, size_t n)
{
    if (n > BSK_FRAME_MAX) return;
    memcpy(f->mem[f->mem_next].b, b, n);
    f->mem[f->mem_next].n = n;
    f->mem_next = (uint8_t)((f->mem_next + 1) % ROGUE_MEM);
}

/* The rule for the transmission (type `type`, 0 if unreadable): the first one targeting it; ROGUE_STORE stores without
 * stopping. A counted rule loses one and is removed at zero. Returns its index, -1 without a rule. */
static int rule_for(rogue_t *f, uint8_t type, const uint8_t *b, size_t n, rogue_rule_t *out)
{
    for (uint8_t i = 0; i < f->n_rules; i++) {
        rogue_rule_t *r = &f->rules[i];
        if (r->type && r->type != type) continue;
        *out = *r;
        if (r->n && --r->n == 0) {
            memmove(&f->rules[i], &f->rules[i + 1], (size_t)(f->n_rules - i - 1) * sizeof *r);
            f->n_rules--;
            i--;
        }
        if (out->act == ROGUE_STORE) {
            store(f, b, n);
            f->applied[ROGUE_STORE]++;
            continue;
        }
        return i;
    }
    return -1;
}

static void emission(rogue_t *f, uint64_t t_end)
{
    bsk_frame_t fr;
    uint8_t b[BSK_FRAME_MAX + 256];
    size_t n = f->cap_n;
    bool ok = n <= BSK_FRAME_MAX && fr_decode(f->cap, n, &fr) == E_OK;
    rogue_rule_t r;
    bool was_held = f->held;
    f->capturing = false;
    if (rule_for(f, ok ? fr.msg[0] : 0, f->cap, n, &r) < 0) {
        emit(f, t_end, f->cap, n, true, 0);
    } else {
        f->applied[r.act]++;
        switch (r.act) {
        case ROGUE_DELAY: emit(f, t_end + r.v, f->cap, n, true, 0); break;
        case ROGUE_LOSS: put_cs(f, t_end, false, false); break;
        case ROGUE_DOUBLE:
            emit(f, t_end, f->cap, n, true, 0);
            emit(f, f->free + r.v, f->cap, n, true, 0);
            break;
        case ROGUE_SWAP:
            if (was_held) {                         /* two holds in a row: the second is sent, then the first */
                emit(f, t_end, f->cap, n, true, 0);
                break;
            }
            memcpy(f->held_b, f->cap, n);
            f->held_n = n;
            f->held = true;
            put_cs(f, t_end, false, false);
            return;
        case ROGUE_FIELD:
        case ROGUE_LENGTH:
        case ROGUE_CLASS: {
            uint8_t cls = ok ? fr.cls : 0;
            if (!ok) {                              /* unreadable: no frame to mutate */
                emit(f, t_end, f->cap, n, true, 0);
                break;
            }
            if (r.act == ROGUE_FIELD && (r.v >> 16) < fr.len) {
                uint16_t k = (uint16_t)(r.v >> 16);
                fr.msg[k] = (r.v & 0x100) ? (uint8_t)(fr.msg[k] ^ r.v) : (uint8_t)r.v;
            } else if (r.act == ROGUE_LENGTH) {
                uint16_t len = (uint16_t)(r.v & 0xFF);
                if (len == 0) len = 1;
                if (len > BSK_MSG_MAX) len = BSK_MSG_MAX;
                for (uint16_t i = fr.len; i < len; i++) fr.msg[i] = (uint8_t)(r.v >> 8);
                fr.len = len;
            } else if (r.act == ROGUE_CLASS) {
                cls = (uint8_t)r.v;
            }
            n = fr_encode(cls, fr.seq, fr.msg, fr.len, b);
            emit(f, t_end, b, n, true, 0);
            break;
        }
        case ROGUE_RAW:
            memcpy(b, f->cap, n);
            if (n) b[(r.v >> 8) % n] ^= (uint8_t)(r.v | 1u);
            emit(f, t_end, b, n, true, 0);
            break;
        case ROGUE_TRUNCATE: emit(f, t_end, f->cap, r.v < n ? r.v : n, true, 0); break;
        case ROGUE_LATE: emit(f, t_end, f->cap, n, true, r.v ? r.v : 1); break;
        default: emit(f, t_end, f->cap, n, true, 0); break;
        }
    }
    if (was_held && f->held) {                      /* the held one goes out behind the next one */
        f->held = false;
        emit(f, f->free, f->held_b, f->held_n, true, 0);
    }
}

/* What the wrapped lens has just sent. */
static void from_inner(rogue_t *f, const lens_sim_out_t *o)
{
    if (o->kind == LENS_SIM_LENS_CS) {
        bool high = o->v != 0;
        f->inner_cs = high;
        if (!high && f->capturing) emission(f, o->t);
        else put_cs(f, o->t, high, false);
        return;
    }
    if (f->capturing) {
        if (f->cap_n < ROGUE_CAP) {
            f->cap[f->cap_n++] = o->v;
            return;
        }
        emit(f, o->t, f->cap, f->cap_n, false, 0);  /* too long to capture: sent unchanged */
        f->capturing = false;
        put(f, o->t, LENS_SIM_BYTE, o->v);
        return;
    }
    if (f->inner_cs && (f->n_rules || f->held)) {
        f->capturing = true;
        f->cap_n = 0;
        f->cap[f->cap_n++] = o->v;
        return;
    }
    put(f, o->t, LENS_SIM_BYTE, o->v);
}

static void pull(rogue_t *f)
{
    lens_sim_out_t o;
    while (lens_sim_out(f->inner, &o)) from_inner(f, &o);
}

static void at(rogue_t *f, uint64_t t)
{
    if (t > f->now) f->now = t;
}

/* ─────────────────────────── lens_sim.h ─────────────────────────── */

static void op_power(void *l, uint64_t t, bool on)
{
    rogue_t *f = l;
    at(f, t);
    lens_sim_power(f->inner, t, on);
    if (!on) {                                      /* unpowered, nothing goes out: what was waiting is lost */
        f->qn = 0;
        f->capturing = f->held = false;
        f->free = f->now;
        f->out_cs = true;                           /* the fall is reported */
        put_cs(f, f->now, false, true);
    }
    pull(f);
}

static bool op_start_powered(void *l, uint64_t t, const lens_sim_powered_t *st)
{
    rogue_t *f = l;
    bool ok;
    at(f, t);
    ok = lens_sim_start_powered(f->inner, t, st);
    pull(f);
    return ok;
}

static void op_body_cs(void *l, uint64_t t, bool high)
{
    rogue_t *f = l;
    at(f, t);
    lens_sim_body_cs(f->inner, t, high);
    pull(f);
}

static void op_byte(void *l, uint64_t t, uint8_t b)
{
    rogue_t *f = l;
    at(f, t);
    lens_sim_byte(f->inner, t, b);
    pull(f);
}

static void op_vd(void *l, uint64_t t)
{
    rogue_t *f = l;
    at(f, t);
    lens_sim_vd(f->inner, t);
    pull(f);
}

static void op_advance(void *l, uint64_t t)
{
    rogue_t *f = l;
    at(f, t);
    lens_sim_advance(f->inner, t);
    pull(f);
}

static uint64_t op_next_event(const void *l)
{
    const rogue_t *f = l;
    uint64_t t = lens_sim_next_event(f->inner);
    if (f->qn && f->q[f->qh].t < t) t = f->q[f->qh].t;
    return t;
}

static bool op_out(void *l, lens_sim_out_t *o)
{
    rogue_t *f = l;
    pull(f);
    if (!f->qn || f->q[f->qh].t > f->now) return false;
    *o = f->q[f->qh];
    f->qh = (f->qh + 1) % ROGUE_Q;
    f->qn--;
    return true;
}

static uint64_t op_byte_us(const void *l) { return lens_sim_byte_us(((const rogue_t *)l)->inner); }
static uint64_t op_tail_us(const void *l) { return lens_sim_lens_cs_tail_us(((const rogue_t *)l)->inner); }
static bool op_blocked(const void *l) { return lens_sim_blocked(((const rogue_t *)l)->inner); }
static bool op_oom(const void *l) { return lens_sim_out_of_model(((const rogue_t *)l)->inner); }
static uint32_t op_unmodelled(const void *l, uint8_t type) { return lens_sim_unmodelled(((const rogue_t *)l)->inner, type); }
static int32_t op_position(const void *l) { return lens_sim_position(((const rogue_t *)l)->inner); }

static const lens_sim_ops_t OPS = {
    "rogue lens", op_power, op_start_powered, op_body_cs, op_byte, op_vd, op_advance, op_next_event, op_out,
    op_byte_us, op_tail_us, op_blocked, op_oom, op_unmodelled, op_position,
};

lens_sim_t lens_sim_rogue(rogue_t *f) { return (lens_sim_t){&OPS, f}; }

/* ─────────────────────────── the bench ─────────────────────────── */

void rogue_init(rogue_t *f, lens_sim_t inner)
{
    memset(f, 0, sizeof *f);
    f->inner = inner;
}

void rogue_rule(rogue_t *f, rogue_rule_t r)
{
    if (f->n_rules < ROGUE_RULES && r.act < ROGUE_N) f->rules[f->n_rules++] = r;
}

void rogue_clear(rogue_t *f)
{
    f->n_rules = 0;
    if (f->held) {
        f->held = false;
        emit(f, f->now, f->held_b, f->held_n, true, 0);
    }
    rogue_cs(f, ROGUE_CS_FOLLOW);
}

void rogue_cs(rogue_t *f, rogue_cs_t mode)
{
    f->cs_mode = mode;
    put_cs(f, f->now, mode == ROGUE_CS_HIGH ? true : mode == ROGUE_CS_LOW ? false : f->inner_cs, true);
}

void rogue_inject(rogue_t *f, const uint8_t *b, size_t n, bool cs, size_t late)
{
    f->injected++;
    emit(f, f->now, b, n, cs, late);
}

bool rogue_inject_mem(rogue_t *f, uint8_t k)
{
    k %= ROGUE_MEM;
    if (!f->mem[k].n) return false;
    rogue_inject(f, f->mem[k].b, f->mem[k].n, true, 0);
    return true;
}

bool rogue_idle(const rogue_t *f) { return !f->qn && !f->capturing && !f->held; }
