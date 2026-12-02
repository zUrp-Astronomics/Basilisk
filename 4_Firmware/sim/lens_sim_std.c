/* The adapter of the standard fake lens (Tamron F051) to the common "fake lens" interface (sim/lens_sim.h): it calls
 * sim/lens_std.c and only converts the output type and the "left powered" state. Linked with sim/lens_std.c by
 * test_std (sim/test/programs.sh).
 *
 * Left powered: the standard carries the layout of its first 0x0A (lstd_start_powered, `grant`), in flow only
 * (without flow, lens_std.c ignores it). Refused, nothing started: service mode (the F051 has no 0x40 channel,
 * 7_Docs/E-Mount/tamron.md § 5.2: ≥ 0x40 refused), a flow without a layout, a layout without a flow. */
#include "lens_sim_std.h"

static void power(void *l, uint64_t t, bool on) { lstd_power(l, t, on); }

static bool start_powered(void *l, uint64_t t, const lens_sim_powered_t *st)
{
    if (st->service || st->flow != (st->grant != NULL)) return false;
    lstd_start_powered(l, t, st->flow, st->grant);
    return true;
}

static void body_cs(void *l, uint64_t t, bool high) { lstd_body_cs(l, t, high); }
static void byte(void *l, uint64_t t, uint8_t b) { lstd_byte(l, t, b); }
static void vd(void *l, uint64_t t) { lstd_vd(l, t); }
static void advance(void *l, uint64_t t) { lstd_advance(l, t); }
static uint64_t next_event(const void *l) { return lstd_next_event(l); }

static bool out(void *l, lens_sim_out_t *o)
{
    lstd_out_t x;
    if (!lstd_out(l, &x)) return false;
    *o = (lens_sim_out_t){x.t, x.kind == LSTD_OUT_BYTE ? LENS_SIM_BYTE : LENS_SIM_LENS_CS, x.v};
    return true;
}

static uint64_t byte_us(const void *l) { return ((const lstd_t *)l)->p.byte_us; }
static uint64_t lens_cs_tail_us(const void *l) { return ((const lstd_t *)l)->p.lens_cs_tail_us; }
static bool blocked(const void *l) { return lstd_blocked(l); }
static bool out_of_model(const void *l) { return lstd_out_of_model(l); }
static uint32_t unmodelled(const void *l, uint8_t type) { return lstd_unmodelled(l, type); }
static int32_t position(const void *l) { return lstd_position(l); }

static const lens_sim_ops_t OPS = {
    "fake Tamron F051", power, start_powered, body_cs, byte, vd, advance, next_event, out,
    byte_us, lens_cs_tail_us, blocked, out_of_model, unmodelled, position,
};

lens_sim_t lens_sim_std(lstd_t *l) { return (lens_sim_t){&OPS, l}; }
