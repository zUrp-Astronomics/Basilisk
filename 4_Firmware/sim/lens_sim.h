/* The common "fake lens" interface: what the simulated PHY (sim/phy_sim.c) and the bench (sim/bench.c) see of a fake
 * lens, whichever it is: the fake 135 (sim/lens135.h) or the standard fake (sim/lens_std.h). Each fake lens plugs in
 * through an adapter (sim/lens_sim_135.c, sim/lens_sim_std.c), its own code unchanged.
 *
 * A fake lens takes what a body would send (bytes, VD edges, BODY_CS, power) and gives back what the lens would
 * (bytes, LENS_CS), on a virtual clock in microseconds. Both models have the same interface shape (lens_std.h:
 * "same shape as lens135.h"): the operations below list it one by one, and an adapter only calls them and converts
 * their output type.
 *
 * One operation differs in shape: the lens left powered. The fake 135 carries the service mode of its previous
 * session (l135_start_powered, `service`), the standard fake the layout of its first 0x0A (lstd_start_powered,
 * `grant`). lens_sim_powered_t carries both; each adapter refuses (returns false, starts nothing) a state it cannot
 * represent, instead of losing it: the 135 refuses a layout (its layout is the traces', not a datum), the standard
 * refuses service mode (it has no 0x40 channel), a flow without a layout and a layout without a flow. */
#ifndef LENS_SIM_H
#define LENS_SIM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum { LENS_SIM_BYTE, LENS_SIM_LENS_CS } lens_sim_out_kind_t;
typedef struct {
    uint64_t            t;
    lens_sim_out_kind_t kind;
    uint8_t             v;        /* byte, or LENS_CS level (1 = high) */
} lens_sim_out_t;

/* The lens left powered (7_Docs/E-Mount/samyang.md § 2.7, tamron.md § 8): what it keeps from the previous
 * session. */
typedef struct {
    bool           flow;          /* in flow: the 135 with the traces' mask, the standard in phase 1 */
    bool           service;       /* fake 135: service mode (0x40 channel); refused by the standard */
    const uint8_t *grant;         /* standard fake: bytes 1 to 16 of the reply to the first 0x0A, in flow
                                   * only; NULL otherwise; refused (non-NULL) by the 135 */
} lens_sim_powered_t;

typedef struct {
    const char *name;
    void     (*power)(void *l, uint64_t t, bool on);
    bool     (*start_powered)(void *l, uint64_t t, const lens_sim_powered_t *st);
    void     (*body_cs)(void *l, uint64_t t, bool high);
    void     (*byte)(void *l, uint64_t t, uint8_t b);
    void     (*vd)(void *l, uint64_t t);
    void     (*advance)(void *l, uint64_t t);
    uint64_t (*next_event)(const void *l);
    bool     (*out)(void *l, lens_sim_out_t *o);
    uint64_t (*byte_us)(const void *l);          /* duration of a byte on the line, model parameter */
    uint64_t (*lens_cs_tail_us)(const void *l);  /* LENS_CS held high after the last byte, model parameter */
    bool     (*blocked)(const void *l);
    bool     (*out_of_model)(const void *l);
    uint32_t (*unmodelled)(const void *l, uint8_t type);
    int32_t  (*position)(const void *l);
} lens_sim_ops_t;

/* A fake lens: its operations and its state. Copied by value. */
typedef struct {
    const lens_sim_ops_t *ops;
    void                 *self;
} lens_sim_t;

static inline void lens_sim_power(lens_sim_t l, uint64_t t, bool on) { l.ops->power(l.self, t, on); }
static inline bool lens_sim_start_powered(lens_sim_t l, uint64_t t, const lens_sim_powered_t *st)
{
    return l.ops->start_powered(l.self, t, st);
}
static inline void lens_sim_body_cs(lens_sim_t l, uint64_t t, bool high) { l.ops->body_cs(l.self, t, high); }
static inline void lens_sim_byte(lens_sim_t l, uint64_t t, uint8_t b) { l.ops->byte(l.self, t, b); }
static inline void lens_sim_vd(lens_sim_t l, uint64_t t) { l.ops->vd(l.self, t); }
static inline void lens_sim_advance(lens_sim_t l, uint64_t t) { l.ops->advance(l.self, t); }
static inline uint64_t lens_sim_next_event(lens_sim_t l) { return l.ops->next_event(l.self); }
static inline bool lens_sim_out(lens_sim_t l, lens_sim_out_t *o) { return l.ops->out(l.self, o); }
static inline uint64_t lens_sim_byte_us(lens_sim_t l) { return l.ops->byte_us(l.self); }
static inline uint64_t lens_sim_lens_cs_tail_us(lens_sim_t l) { return l.ops->lens_cs_tail_us(l.self); }
static inline bool lens_sim_blocked(lens_sim_t l) { return l.ops->blocked(l.self); }
static inline bool lens_sim_out_of_model(lens_sim_t l) { return l.ops->out_of_model(l.self); }
static inline uint32_t lens_sim_unmodelled(lens_sim_t l, uint8_t type) { return l.ops->unmodelled(l.self, type); }
static inline int32_t lens_sim_position(lens_sim_t l) { return l.ops->position(l.self); }

/* The adapters are declared next to each model, so that a program includes only the one it links:
 * lens_sim_135 (sim/lens_sim_135.h), lens_sim_std (sim/lens_sim_std.h). The object stays the caller's, which
 * initialises it (l135_init, lstd_init) and can still read its fields. */

#endif
