/* The "standard" fake lens, the Tamron F051: the interface and the parameters, written by hand. Run by test_lens_std,
 * and by test_std through lens_sim_std.c. Sources: 7_Docs/E-Mount/tamron.md and protocol.md; the static analysis of
 * firmware 3.01 of the F051, the only source of tamron.md (tamron.md § 0; 7_Docs/E-Mount/provenance.md, "Evidence is
 * scoped").
 *
 * The F051 seen from the wire: the model takes what a body would send (bytes, VD edges, BODY_CS, power) and gives back
 * what the F051 would (bytes, LENS_CS), on a virtual clock in microseconds. Same interface shape as the fake 135,
 * prefix lstd_.
 *
 * The behaviour is the one 7_Docs/E-Mount/tamron.md describes ("§ n" in lens_std.c and its tests), cited at each
 * mechanism; what the analysis establishes and tamron.md does not publish is said as such, without a reference.
 * What the analysis leaves [ASSUMED] (not established) and the model must still fix is a parameter below; what the
 * model does not follow is a simplification declared at the top of lens_std.c.
 *
 * What is served: the board's send allowlist (components/bench_core/bench_core.c: 0x01, 0x03, 0x04, 0x07, 0x08, 0x09,
 * 0x0A, 0x0B, 0x0D, 0x10, 0x1C, 0x1D, 0x3F), plus 0x19 and 0x1B for the reply states (§ 2.6, § 5.4). The phase and
 * state guards (§ 2.2) hold for all types: a refused type gets its 0x02 (§ 2.3), served or not. A type accepted
 * outside what is served is consumed by its length (§ 2.2) and counted "unmodelled" (lstd_unmodelled), with no reply
 * nor effect, if it changes no state the body observes; otherwise it puts the model "out of model"
 * (lstd_out_of_model): the model goes silent, and a test must see it. 0x14 (exit from the application, § 6.1)
 * "blocks" it (lstd_blocked) until power-off. */
#ifndef LENS_STD_H
#define LENS_STD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* ── Parameters: every delay or value the code does not give is here; the source of the default value is in
 *    lstd_params_default ── */
typedef struct {
    /* Physical layer (lens_std.c, "Physical layer") */
    uint64_t byte_us;            /* duration of a byte: 10 bits at 750 000 baud [E] */
    uint64_t lens_cs_lead_us;    /* LENS_CS raised -> start of the first byte: empty loops (§ 2.8) [ASSUMED] */
    uint64_t lens_cs_tail_us;    /* end of the last byte -> LENS_CS lowered: latency of the background loop,
                                  * capped by a 200 µs fallback [ASSUMED]; 0 (real Sony) to hundreds of µs */
    uint64_t tx_poll_us;         /* transmit conditions met -> LENS_CS raised: latency of the task [ASSUMED] */
    uint64_t boot_us;            /* power-on -> start of the handshake [ASSUMED] */
    uint64_t hs_us;              /* LENS_CS raised by the handshake -> its second step (§ 2.8) [ASSUMED] */
    /* Background loop (§ 2.5, § 2.6) */
    uint64_t loop_us;            /* BODY_CS fallen -> frame handled by the background loop [ASSUMED] */
    uint64_t defer_us;           /* deferred reply ready -> sent by the background task (§ 2.6) [ASSUMED] */
    uint64_t service_us;         /* link open -> focus module in service [ASSUMED] */
    uint64_t frame_period_us;    /* 0: the frame routine runs only on VD edges; otherwise also on an internal
                                  * clock of this period (§ 2.5) [ASSUMED] */
    uint64_t q05_us, q06_us;     /* frame routine -> 0x05 / 0x06 queued by their interrupts (§ 2.5) [ASSUMED] */
    /* Homing (§ 3) */
    uint64_t homing_busy_us;     /* busy wait of step 3, background loop blocked [ASSUMED] */
    uint64_t homing_ref_us;      /* step 1 -> servo settled (step 4): referencing of the modules [ASSUMED] */
    bool     homing_fails;       /* an error flag of the focus or the iris: `10 01` instead of `10 00` [ASSUMED] */
    int32_t  home_pos;           /* position after a focus homing (bit 3 of 0x10) [ASSUMED] */
    /* 0x1B (§ 5.4) */
    uint64_t iris_1b_us;         /* 0x1B -> the condition on the iris module true (waiting -> ready) [ASSUMED];
                                  * UINT64_MAX: never */
    uint8_t  r1b[10];            /* the 10 bytes of the 1B reply after the type, taken from the iris module [ASSUMED] */
    /* Values of the lens, read from its memory or computed at run time */
    uint32_t serial;             /* 0x08, offsets 27-30: serial number of the unit [ASSUMED] */
    uint32_t steps_per_s;        /* speed of the focus motor [ASSUMED] */
    uint16_t lim_low, lim_high;  /* limits of the target (§ 4.3) [I] */
    uint16_t soft_low, soft_high;/* software limits (§ 4.3) [ASSUMED] */
    uint16_t soft_margin;        /* the margin of the software limit flags [ASSUMED] */
    uint16_t hard_low, hard_high;/* hard end stops: two quantities of the focus module minus an offset
                                  * (§ 4.3, § 4.6) [I] */
    int32_t  initial_position;   /* mechanical position at power-on [ASSUMED] */
} lstd_params_t;

void lstd_params_default(lstd_params_t *p);

/* ── Emitted faults, set by the test (like l135_faults_t) ── */
typedef struct {
    bool     silent;          /* the lens emits no frame (no byte, no LENS_CS); the handshake stays */
    uint64_t delay_us;        /* each class 2/3 frame leaves that much later */
    uint16_t truncate_after;  /* each class 2/3 frame is cut after k bytes (0: no) */
    bool     frozen_position; /* the focus motor is driven but the position stays where it is */
} lstd_faults_t;

/* ── Outputs on the wire, timestamped ── */
typedef enum { LSTD_OUT_BYTE, LSTD_OUT_LENS_CS } lstd_out_kind_t;
typedef struct {
    uint64_t        t;
    lstd_out_kind_t kind;
    uint8_t         v;        /* byte, or LENS_CS level (1 = high) */
} lstd_out_t;

#define LSTD_OUT_CAP 8192u
#define LSTD_RING 3072u       /* receive ring (§ 2.8) */
#define LSTD_RX_SLOTS 8u      /* received frames waiting for the background loop (§ 2.8) */
#define LSTD_BUF 512u         /* one transmit buffer (static analysis, not published) */

/* Phase and reply state (§ 2.1). */
enum { LSTD_INIT = 1, LSTD_FLOW };
enum { LSTD_FREE = 1, LSTD_WAIT, LSTD_READY };

/* The transmit buffers: each is memory the DMA reads during transmission. */
enum { LSTD_B05, LSTD_B06, LSTD_BREP, LSTD_BERR, LSTD_NBUF };

typedef struct {
    lstd_params_t p;
    lstd_faults_t f;
    uint64_t now;

    /* ── power, blocking, out of model ── */
    bool powered;
    bool blocked;                 /* out of the application (0x14, § 6.1) */
    bool oom;                     /* out of model */
    const char *oom_why;
    uint32_t unmodelled[256];     /* per type: types accepted outside what is served, unmodelled variants */
    const char *unmodelled_why;
    uint32_t silenced;            /* frames silenced by the "silent" fault */
    uint32_t replaced;            /* frames replaced in the transmit queue before leaving */
    uint64_t t_power;
    uint64_t busy_until;          /* the background loop does not run before this instant (homing, step 3) */

    /* ── pins, handshake, link ── */
    bool     body_cs, lens_cs;
    uint64_t t_body_cs, t_lens_cs;/* instant of the last level change */
    int      hs;                  /* 0 waiting, 1 awaits BODY_CS high, 2 LENS_CS high, 3 awaits BODY_CS low, 4 open */
    uint64_t t_hs;
    bool     link;                /* reception armed */
    bool     in_service;          /* focus module in service */
    uint64_t t_link;

    /* ── reception (§ 2.8) ── */
    uint8_t  ring[LSTD_RING];
    uint32_t dma;                 /* next DMA write into the ring */
    uint32_t off;                 /* start of the current slot */
    bool     rx_open;             /* a BODY_CS rising edge opened the slot */
    uint32_t q_off[LSTD_RX_SLOTS];/* closed frames, waiting for the background loop */
    uint64_t q_t[LSTD_RX_SLOTS];
    uint8_t  q_n;

    /* ── session (§ 2.1) ── */
    int      phase;               /* LSTD_INIT, LSTD_FLOW */
    int      rstate;              /* LSTD_FREE, LSTD_WAIT, LSTD_READY (deferred reply ready) */
    uint8_t  rtype;               /* type of the pending reply */
    uint64_t t_rstate;

    /* ── flow (§ 2.4, § 2.5) ── */
    uint16_t pos05[19], pos06[9]; /* offset of each block in its buffer; 0: block not granted */
    uint16_t end05, end06;        /* end of the granted blocks */
    uint16_t w06;                 /* write pointer of 0x06: the acks are appended there */
    uint16_t seq;                 /* class 1 sequence */
    bool     arm05, arm06;        /* interrupts that queue 0x05 / 0x06, armed */
    uint64_t t_q05, t_q06;
    uint64_t t_frame;             /* next frame routine on the internal clock */
    bool     referenced;          /* referenced by a homing (after step 2) */

    /* ── homing (§ 3) ── */
    int      hstep;               /* -1: no task; 0 to 4 */
    uint8_t  hmask;               /* offset 0 of the request, bits 3 (focus) and 2 (iris) */
    uint64_t t_hstep;

    /* ── focus job (§ 4.1) ── */
    int      jtype;               /* stop (0x1C), 0x1D, rest: J_STOP, J_GOTO, J_REST of lens_std.c */
    bool     jdone, jnew, jengaged, jerr;
    uint16_t jtarget;
    uint8_t  jmsg[5];
    /* motor (simplification S3) */
    int64_t  m0;
    uint64_t t_m0;
    bool     moving;
    int      dir;
    int32_t  target;

    /* ── transmission (§ 2.8) ── */
    uint8_t  buf[LSTD_NBUF][LSTD_BUF];
    int      pend;                /* queued buffer, -1 none */
    uint16_t pend_len;
    uint64_t t_pend;
    int      tx;                  /* buffer being sent, -1 none */
    uint16_t tx_len, tx_i;
    int      tx_state;            /* 0 free, 1 LENS_CS high, 2 bytes, 3 last byte done */
    uint64_t t_tx;

    /* ── outputs ── */
    lstd_out_t out[LSTD_OUT_CAP];
    uint32_t   out_head, out_n;
} lstd_t;

/* ── API (same shape as lens135.h) ── */
void lstd_init(lstd_t *l, const lstd_params_t *p);    /* powered off, clock at 0 */
void lstd_power(lstd_t *l, uint64_t t, bool on);       /* power-on (initial state, § 2.1) or power-off */
/* Lens left powered (§ 8): the link has been open for long, the modules in service and referenced; `flow`: it
 * is in flow, the layout set by a first 0x0A whose reply bytes 1 to 16 `grant` carries; otherwise in init phase,
 * without layout. */
void lstd_start_powered(lstd_t *l, uint64_t t, bool flow, const uint8_t grant[16]);
void lstd_body_cs(lstd_t *l, uint64_t t, bool high);
void lstd_byte(lstd_t *l, uint64_t t, uint8_t b);      /* a received byte (end of its last bit) */
void lstd_vd(lstd_t *l, uint64_t t);                   /* a VD edge */
void lstd_advance(lstd_t *l, uint64_t t);              /* runs the model up to t */
uint64_t lstd_next_event(const lstd_t *l);             /* next instant the model acts on its own */
bool lstd_out(lstd_t *l, lstd_out_t *o);               /* next output, in order */

bool lstd_blocked(const lstd_t *l);
bool lstd_out_of_model(const lstd_t *l);
uint32_t lstd_unmodelled(const lstd_t *l, uint8_t type);
int32_t lstd_position(const lstd_t *l);                /* mechanical position, for the fault tests */

#endif
