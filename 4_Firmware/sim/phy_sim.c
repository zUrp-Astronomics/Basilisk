/* The simulated PHY (contract in phy_sim.h): the wire between the board and the fake lens (lens_sim.h); the board's
 * reception, presence and FAULTs (rx_t, pres_t, fault_t of components/phy/phy_common.c); the recorded lines and rails
 * (phy_sim_wires); injected faults. Compiled by 4_Firmware/run.sh into the benches that play the wire. */
#include "phy_sim.h"

#include <string.h>

#include "phy_common.h"

#define GUARD_US 40u            /* the board's BODY_CS guard, on each side */
#define BODY_CAP 8192u
#define EV_CAP 1024u
#define INJ_CAP 8192u           /* injected lens transmissions: bytes and LENS_CS edges */

typedef struct { uint64_t t; bool is_cs; uint8_t v; } body_out_t;

static struct {
    lens_sim_t lens;
    uint64_t   now;
    body_out_t body[BODY_CAP];
    uint32_t   body_head, body_n;
    uint64_t   body_free;       /* end of the last scheduled transmission */
    uint64_t   vd_period, vd_next;
    bsk_phy_event_t ev[EV_CAP];
    uint32_t   ev_head, ev_n;
    lens_sim_out_t inj[INJ_CAP]; /* what phy_sim_lens_raw makes the lens transmit */
    uint32_t   inj_head, inj_n;
    uint64_t   inj_free;        /* end of the last injected transmission */
    rx_t       rx;              /* the reception, the board's (components/phy/phy.c) */
    bool       send_bus_error;  /* the next bsk_phy_send returns E_BUS */
    bool       send_written;    /* the next frame of type written_type goes out, then E_BUS_WRITTEN is returned */
    uint8_t    written_type;
    phy_sim_fault_fn fault;     /* the lost or corrupt frame; NULL: none */
    bool       lens_cs;
    bool       d2_pin;          /* D2 level: true = present */
    pres_t     pres;            /* the presence and the lock, as on the board */
    fault_t    rail_fault[2];   /* the rail FAULTs, as on the board, indexed by bsk_rail_t */
    phy_sim_wires_t w;          /* recorded, no effect on the wire (phy_sim.h) */
} g;

static void push_event(const bsk_phy_event_t *e)
{
    if (g.ev_n == EV_CAP) {     /* the caller does not read its events: drop the oldest */
        g.ev_head = (g.ev_head + 1) % EV_CAP;
        g.ev_n--;
    }
    g.ev[(g.ev_head + g.ev_n) % EV_CAP] = *e;
    g.ev_n++;
}

/* What the reception has to return, judged at time `t`, as drain of components/phy/phy.c. */
static void drain(uint64_t t)
{
    bsk_phy_event_t e = {.kind = BSK_PHY_FRAME};
    while (rx_next(&g.rx, t, &e)) {
        phy_sim_fate_t k = e.kind == BSK_PHY_FRAME && g.fault ? g.fault(false, &e.u.frame) : PHY_SIM_PASS;
        if (k == PHY_SIM_LOSE) continue;
        if (k == PHY_SIM_GARBLE) {              /* its bytes, discarded */
            uint8_t b[BSK_FRAME_MAX];
            size_t n = fr_encode(e.u.frame.cls, e.u.frame.seq, e.u.frame.msg, e.u.frame.len, b);
            e.kind = BSK_PHY_ERROR;
            e.u.err = E_FRAMING;
            phy_raw(&e.u.raw, b, n);
        }
        push_event(&e);
    }
}

/* The listening window (bsk_phy.h, bsk_phy_lines): open while the lines are driven, closed by
 * bsk_phy_lines(false) and by the lock's cut (cut), which empty the reception (rx_clear). */
static bool heard(void) { return g.w.txd != PHY_SIM_REST; }

/* One lens output, from the fake lens or injected. A byte goes to the stream, judged at its time, while the listening
 * window is open; closed, it is lost, as on the board, where RXD is not routed to the UART. LENS_CS is only
 * published, always. The buffer always has room after drain (rx_next, phy_common.h). */
static void from_lens(const lens_sim_out_t *o)
{
    if (o->kind == LENS_SIM_BYTE) {
        if (!heard()) return;
        g.rx.b[g.rx.n] = o->v;
        rx_got(&g.rx, 1, o->t);
        drain(o->t);
    } else {
        bsk_phy_event_t e = {.kind = BSK_PHY_LENS_CS, .t_us = o->t};
        bool high = o->v != 0;
        if (high == g.lens_cs) return;
        g.lens_cs = high;
        e.u.level = high;
        push_event(&e);
    }
}

static void drain_lens(void)
{
    lens_sim_out_t o;
    while (lens_sim_out(g.lens, &o)) from_lens(&o);
}

/* The confirmed insertion is held in g.pres (pres_next returns it), never in the queue. */
static void d2_report(void) { (void)pres_sample(&g.pres, g.d2_pin, g.now); }

/* The deadline of a drop, UINT64_MAX if none: that of the board's esp_timer. */
static uint64_t d2_due(void) { return g.pres.pend ? g.pres.pend_t + D2_DROP_US : UINT64_MAX; }

static void cut(void);

/* The deadline, as the board's callback (drop_expire of components/phy/phy.c): D2 read again, the cut if absent;
 * otherwise, the bounce in the queue, for the log. */
static void d2_expire(void)
{
    bsk_phy_event_t e = {.kind = BSK_PHY_BOUNCE, .t_us = g.now};
    if (pres_expire(&g.pres, !g.d2_pin, g.now)) cut();
    if (g.d2_pin) push_event(&e);
}

static void schedule(bool is_cs, uint8_t v, uint64_t t)
{
    if (g.body_n == BODY_CAP) return;
    g.body[(g.body_head + g.body_n) % BODY_CAP] = (body_out_t){t, is_cs, v};
    g.body_n++;
}

static void schedule_bytes(const uint8_t *b, size_t n)
{
    uint64_t t = g.body_free > g.now ? g.body_free : g.now;
    schedule(true, 1, t);
    t += GUARD_US;
    for (size_t i = 0; i < n; i++) {
        t += lens_sim_byte_us(g.lens);
        schedule(false, b[i], t);
    }
    t += GUARD_US;
    schedule(true, 0, t);
    g.body_free = t;
}

void phy_sim_init(lens_sim_t lens, uint64_t t0)
{
    memset(&g, 0, sizeof g);
    g.lens = lens;
    g.now = t0;
    g.body_free = t0;
}

uint64_t phy_sim_now(void) { return g.now; }

uint64_t phy_sim_next(void)
{
    uint64_t t = lens_sim_next_event(g.lens);
    if (g.body_n && g.body[g.body_head].t < t) t = g.body[g.body_head].t;
    if (g.inj_n && g.inj[g.inj_head].t < t) t = g.inj[g.inj_head].t;
    if (g.vd_period && g.vd_next < t) t = g.vd_next;
    if (rx_deadline(&g.rx) < t) t = rx_deadline(&g.rx);
    if (d2_due() < t) t = d2_due();                 /* the deadline of a drop */
    if (g.pres.drop || g.pres.ins) t = g.now;       /* a held presence is due now */
    return t < g.now ? g.now : t;
}

void phy_sim_run(uint64_t t)
{
    for (;;) {
        uint64_t tb = g.body_n ? g.body[g.body_head].t : UINT64_MAX;
        uint64_t tv = g.vd_period ? g.vd_next : UINT64_MAX;
        uint64_t tl = lens_sim_next_event(g.lens);
        uint64_t td = pres_deadline(&g.pres);
        uint64_t ti = g.inj_n ? g.inj[g.inj_head].t : UINT64_MAX;
        uint64_t tr = rx_deadline(&g.rx);
        uint64_t tx = d2_due();
        uint64_t tn = tb < tv ? tb : tv;
        if (tl < tn) tn = tl;
        if (td < tn) tn = td;
        if (ti < tn) tn = ti;
        if (tr < tn) tn = tr;
        if (tx < tn) tn = tx;
        if (tn > t) break;
        if (tn > g.now) g.now = tn;
        if (tb == tn) {
            body_out_t o = g.body[g.body_head];
            g.body_head = (g.body_head + 1) % BODY_CAP;
            g.body_n--;
            if (o.is_cs) lens_sim_body_cs(g.lens, g.now, o.v != 0);
            else lens_sim_byte(g.lens, g.now, o.v);
        } else if (tv == tn) {
            g.vd_next += g.vd_period;
            phy_sim_vd_edge();
        } else if (tx == tn) {
            d2_expire();
        } else if (td == tn) {
            d2_report();
        } else if (ti == tn) {
            lens_sim_out_t o = g.inj[g.inj_head];
            g.inj_head = (g.inj_head + 1) % INJ_CAP;
            g.inj_n--;
            from_lens(&o);
        } else if (tr == tn) {
            drain(g.now);                           /* a stale frame start, discarded bytes to report */
        } else {
            lens_sim_advance(g.lens, g.now);
        }
        drain_lens();
    }
    if (t > g.now) g.now = t;
    lens_sim_advance(g.lens, g.now);
    drain_lens();
}

void phy_sim_raw(const uint8_t *b, size_t n) { schedule_bytes(b, n); }

void phy_sim_raw_cs_low(const uint8_t *b, size_t n)
{
    uint64_t t = g.body_free > g.now ? g.body_free : g.now;
    for (size_t i = 0; i < n; i++) {
        t += lens_sim_byte_us(g.lens);
        schedule(false, b[i], t);
    }
    g.body_free = t;
}

void phy_sim_vd_edge(void)
{
    bsk_phy_event_t e = {.kind = BSK_PHY_VD, .t_us = g.now};
    lens_sim_vd(g.lens, g.now);
    push_event(&e);
    drain_lens();
}

/* As the board (bus_error of components/phy/phy.c): the reception emptied, the error carries what it had not yet
 * reported (rx_flush). Listening window closed, nothing: the board reports none (on_uart). */
void phy_sim_bus_error(void)
{
    bsk_phy_event_t e = {.kind = BSK_PHY_ERROR, .t_us = g.now};
    if (!heard()) return;
    e.u.err = E_BUS;
    rx_flush(&g.rx, &e.u.raw);
    push_event(&e);
}

static void inject(uint64_t t, lens_sim_out_kind_t kind, uint8_t v)
{
    if (g.inj_n == INJ_CAP) return;
    g.inj[(g.inj_head + g.inj_n) % INJ_CAP] = (lens_sim_out_t){t, kind, v};
    g.inj_n++;
}

/* LENS_CS raised, the first `n - late` bytes, LENS_CS dropped (lens_cs_tail_us after them if late = 0, with the last
 * of them otherwise), then the last `late`. */
static void lens_raw(const uint8_t *b, size_t n, size_t late)
{
    uint64_t t = g.inj_free > g.now ? g.inj_free : g.now;
    inject(t, LENS_SIM_LENS_CS, 1);
    for (size_t i = 0; i < n - late; i++) {
        t += lens_sim_byte_us(g.lens);
        inject(t, LENS_SIM_BYTE, b[i]);
    }
    if (!late) t += lens_sim_lens_cs_tail_us(g.lens);
    inject(t, LENS_SIM_LENS_CS, 0);
    for (size_t i = n - late; i < n; i++) {
        t += lens_sim_byte_us(g.lens);
        inject(t, LENS_SIM_BYTE, b[i]);
    }
    g.inj_free = t;
}

void phy_sim_lens_raw(const uint8_t *b, size_t n) { lens_raw(b, n, 0); }
void phy_sim_lens_raw_late(const uint8_t *b, size_t n, size_t late) { lens_raw(b, n, late); }

void phy_sim_send_bus_error(void) { g.send_bus_error = true; }

void phy_sim_send_bus_written(uint8_t type)
{
    g.send_written = true;
    g.written_type = type;
}

void phy_sim_fault(phy_sim_fault_fn fn) { g.fault = fn; }

static void body_cs_to_lens(bool high);

/* The lock's cut, that of the board's interrupt (cut of components/phy/phy.c): the rails, then TXD, BODY_CS and the VD
 * at rest, the listening window closed. Released, BODY_CS falls for the fake lens (the pull-down), as
 * bsk_phy_lines(false). */
static void cut(void)
{
    g.w.rail[BSK_RAIL_LOGIC] = g.w.rail[BSK_RAIL_MOTOR] = false;
    g.vd_period = 0;
    body_cs_to_lens(false);
    g.w.txd = g.w.body_cs = g.w.vd = PHY_SIM_REST;
    rx_clear(&g.rx);
}

/* The drop (an edge to "absent") is the board's interrupt (detect_isr): lens present, the deadline armed on the first
 * edge (d2_due); absent, cut and lock within this very call. */
void phy_sim_d2(bool present)
{
    if (g.d2_pin && !present && pres_edge(&g.pres, g.now) == PRES_CUT) cut();
    g.d2_pin = present;
    d2_report();
}

/* The board's FAULT# interrupt (fault_isr of components/phy/phy.c), on the level the test gives: the change or changes,
 * at the same time (fault_events). */
void phy_sim_rail_fault(bsk_rail_t rail, bool active)
{
    bsk_phy_event_t e[2];
    uint8_t n = fault_events(fault_edge(&g.rail_fault[rail], active), rail, g.w.rail[rail], g.now, e);
    for (uint8_t i = 0; i < n; i++) push_event(&e[i]);
}

void phy_sim_mounted(void)
{
    g.d2_pin = true;
    g.pres.present = g.pres.raw = true;
    g.pres.since = g.now;
}

/* ─────────────────────────── bsk_phy.h ─────────────────────────── */

bsk_err_t bsk_phy_send(const bsk_frame_t *f)
{
    uint8_t b[BSK_FRAME_MAX];
    bsk_err_t e = E_OK;
    if (g.send_bus_error) {     /* injected: the simulated wire has no other electrical fault */
        g.send_bus_error = false;
        return E_BUS;
    }
    if (g.send_written && f->msg[0] == g.written_type) {   /* injected: written, the end of its sending not seen */
        g.send_written = false;
        e = E_BUS_WRITTEN;
    }
    if (g.fault && g.fault(true, f) != PHY_SIM_PASS) return e;   /* lost on the wire */
    if (g.w.body_cs == PHY_SIM_REST) return e;   /* lines released, TXD not routed: nothing goes out */
    schedule_bytes(b, fr_encode(f->cls, f->seq, f->msg, f->len, b));
    return e;
}

static void body_cs_to_lens(bool high)
{
    uint64_t t = g.body_free > g.now ? g.body_free : g.now;
    schedule(true, high ? 1 : 0, t);
    g.body_free = t;
}

/* Released, the command drives nothing, and the fake lens always sees it low (the pull-down). */
void bsk_phy_body_cs(bool high)
{
    if (g.w.body_cs == PHY_SIM_REST) return;
    body_cs_to_lens(high);
    g.w.body_cs = high ? PHY_SIM_HIGH : PHY_SIM_LOW;
}

/* The level the fake lens has set up to the simulation's current time. */
bool bsk_phy_lens_cs(void) { return g.lens_cs; }

bool bsk_phy_vd(uint16_t hz)
{
    if (hz && !g.pres.present) return false;       /* the presence lock: no VD without a lens */
    g.vd_period = hz ? 1000000u / hz : 0;
    g.vd_next = g.now + g.vd_period;
    g.w.vd = hz ? PHY_SIM_HIGH : PHY_SIM_REST;
    return true;
}

/* The rails are recorded and have no effect on the fake lens, whose power the caller controls (lens_sim_power). */
bool bsk_phy_rail(bsk_rail_t rail, bool on)
{
    if (on && !g.pres.present) return false;       /* the lock */
    if (on && !g.w.rail[rail]) g.w.rail_t[rail] = g.now;
    g.w.rail[rail] = on;
    return true;
}

/* Released, BODY_CS falls through the pull-down: the fake lens sees it low, as after bsk_phy_body_cs(false); the
 * listening window closes. Driven, it opens, empty; driven again (the resume), it stays open. */
bool bsk_phy_lines(bool drive)
{
    if (drive && !g.pres.present) return false;    /* the presence lock: lines not driven without a lens */
    if (!drive) {
        body_cs_to_lens(false);
        rx_clear(&g.rx);
    }
    g.w.txd = drive ? PHY_SIM_HIGH : PHY_SIM_REST;
    g.w.body_cs = drive ? PHY_SIM_LOW : PHY_SIM_REST;
    return true;
}

const phy_sim_wires_t *phy_sim_wires(void) { return &g.w; }

/* The presence first, at its rank in time order (pres_next); then the queue. */
bool bsk_phy_poll(bsk_phy_event_t *ev)
{
    if (pres_next(&g.pres, g.ev_n ? g.ev[g.ev_head].t_us : UINT64_MAX, ev)) return true;
    if (g.ev_n == 0) return false;
    *ev = g.ev[g.ev_head];
    g.ev_head = (g.ev_head + 1) % EV_CAP;
    g.ev_n--;
    return true;
}

/* The board's counters (bsk_phy.h): zero here, neither the board's bounded queue nor a UART; the FAULTs, counted as on
 * the board. */
void bsk_phy_stats(bsk_phy_stats_t *st)
{
    memset(st, 0, sizeof *st);
    st->fault_motor = g.rail_fault[BSK_RAIL_MOTOR].n;
    st->fault_logic = g.rail_fault[BSK_RAIL_LOGIC].n;
}
