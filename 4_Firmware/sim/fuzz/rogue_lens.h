/* The rogue lens of fuzz_session: an adapter of the common "fake lens" interface (sim/lens_sim.h) that wraps another
 * one, the fake 135 or the standard fake lens, without changing their code. What the wrapped lens sends passes
 * unchanged, except what the rules set by the bench capture; the bench adds transmissions of its own (a frame stored
 * from an earlier session, a template, raw bytes) and forces LENS_CS.
 *
 * It does not imitate a real lens: it tests the board against what nobody foresaw. The semantic coherence of what the
 * lens says is not the board's to judge; only the board's reaction is. What it cannot represent it refuses like the
 * wrapped lens (lens_sim.h): the "stayed powered" state, blocking and out of model are those of the wrapped lens,
 * passed through unchanged; a bench that sees them does not judge the end of a case.
 *
 * A captured transmission runs from its first byte to the LENS_CS fall that follows it (the LENS_CS rise passes at once,
 * otherwise the handshake would wait for a transmission that only comes after it). A transmission is captured only if a
 * rule is set or if the line is still busy with a previous transmission; it then leaves, transformed or not, at its
 * original end at the earliest: a captured transmission is therefore always shifted by its own duration, a lens without
 * rules never is. A single wire: everything that goes out is queued in transmission order, each output after the previous
 * one (a busy line delays the next one by as much). The board's reception thus receives non-decreasing instants (the
 * contract of rx_t, components/phy/phy_common.h).
 *
 * Content is mutated at frame level, checksum recomputed (fr_encode): a byte mutation without a recomputed checksum
 * never reaches lens_rx (it ends as an E_FRAMING); raw bytes are mutated separately (ROGUE_RAW, ROGUE_TRUNCATE). */
#ifndef ROGUE_LENS_H
#define ROGUE_LENS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "bsk_phy.h"
#include "lens_sim.h"

/* What a rule does to a captured transmission. `v` is the rule's parameter. */
typedef enum {
    ROGUE_DELAY,    /* timing: sent v µs after its original end */
    ROGUE_LOSS,     /* order: nothing is sent (LENS_CS falls) */
    ROGUE_DOUBLE,   /* order: sent twice, v µs apart */
    ROGUE_SWAP,     /* order: held, sent after the next one (or at rogue_clear) */
    ROGUE_FIELD,    /* content: message byte v >> 16 (type included) becomes (v & 0xFF), xor if v & 0x100;
                       checksum recomputed; outside the message, nothing */
    ROGUE_LENGTH,   /* content: message cut or extended to v & 0xFF bytes (padded with v >> 8 & 0xFF) */
    ROGUE_CLASS,    /* content: the frame class becomes v & 0xFF (checksum recomputed) */
    ROGUE_RAW,      /* bus: transmission byte (v >> 8) % n xor (v | 1) & 0xFF, checksum not recomputed */
    ROGUE_TRUNCATE, /* bus: only the first v bytes are sent, a frame start left unfinished */
    ROGUE_LATE,     /* timing: LENS_CS falls before the last v bytes (the Sony, phy_sim_lens_raw_late) */
    ROGUE_STORE,    /* stored in memory (rogue_inject_mem), sent unchanged; does not consume the rule */
    ROGUE_N
} rogue_act_t;

/* A rule: its action, the type of the first message it targets (0: any transmission, an unreadable one included), the
 * number of transmissions it still takes (0: until rogue_clear), its parameter. */
typedef struct {
    uint8_t  act;
    uint8_t  type;
    uint16_t n;
    uint32_t v;
} rogue_rule_t;

#define ROGUE_RULES   8u
#define ROGUE_MEM     8u
#define ROGUE_Q       16384u
#define ROGUE_CAP     1024u   /* largest captured transmission: beyond, it is sent unchanged */

/* Forced LENS_CS: follows the wrapped lens, held high, held low. */
typedef enum { ROGUE_CS_FOLLOW, ROGUE_CS_HIGH, ROGUE_CS_LOW } rogue_cs_t;

typedef struct {
    lens_sim_t     inner;
    uint64_t       now;
    /* the captured transmission */
    bool           capturing;
    uint8_t        cap[ROGUE_CAP];
    size_t         cap_n;
    bool           inner_cs;         /* LENS_CS level of the wrapped lens */
    bool           out_cs;           /* the level sent out */
    rogue_cs_t       cs_mode;
    /* the transmission held by ROGUE_SWAP */
    bool           held;
    uint8_t        held_b[ROGUE_CAP];
    size_t         held_n;
    /* the output, in order */
    lens_sim_out_t q[ROGUE_Q];
    uint32_t       qh, qn;
    uint64_t       free;             /* instant of the last queued output */
    rogue_rule_t     rules[ROGUE_RULES];
    uint8_t        n_rules;
    struct {
        uint8_t b[BSK_FRAME_MAX];
        size_t  n;
    } mem[ROGUE_MEM];
    uint8_t        mem_next;
    uint32_t       applied[ROGUE_N]; /* transformed transmissions, per action */
    uint32_t       injected;         /* transmissions injected by the bench */
} rogue_t;

/* The rogue lens wrapping `inner` (initialised by the caller), without rules. */
void rogue_init(rogue_t *f, lens_sim_t inner);
lens_sim_t lens_sim_rogue(rogue_t *f);

/* One more rule (ignored beyond ROGUE_RULES). */
void rogue_rule(rogue_t *f, rogue_rule_t r);
/* Removes every rule; the transmission held by ROGUE_SWAP is sent; LENS_CS follows again. */
void rogue_clear(rogue_t *f);
/* LENS_CS forced or followed, from the current instant. */
void rogue_cs(rogue_t *f, rogue_cs_t mode);
/* A bench transmission at the current instant, after what is already queued: LENS_CS raised (if `cs`), the bytes,
 * LENS_CS dropped; the last `late` bytes after the fall (0: none). */
void rogue_inject(rogue_t *f, const uint8_t *b, size_t n, bool cs, size_t late);
/* Sends the frame ROGUE_STORE stored in slot `k` (modulo ROGUE_MEM); false if the slot is empty. */
bool rogue_inject_mem(rogue_t *f, uint8_t k);
/* Nothing in progress or queued: the output is empty, nothing is captured or held. */
bool rogue_idle(const rogue_t *f);

#endif
