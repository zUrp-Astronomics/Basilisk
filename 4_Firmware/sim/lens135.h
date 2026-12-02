/* The fake Samyang AF 135, the interface and the parameters; read by lens_sim_135.c, test_lens135, replay and the
 * firmware benches on the fake 135. Sources: 7_Docs/E-Mount/samyang.md; the traces of a real AF 135 with firmware
 * 1.05 (4_Firmware/traces); the static analysis of firmware 1.06 that samyang.md labels as such (samyang.md § 0;
 * 7_Docs/E-Mount/provenance.md, "Evidence is scoped").
 *
 * The fake 135, seen from the wire: it receives what a body would send (bytes, VD edges, BODY_CS, power) and returns
 * what the 135 would return (bytes, LENS_CS), on a virtual clock in µs. Whatever neither samyang.md nor a trace settles
 * is a parameter below, with the source of its default value, or a simplification declared in lens135.c.
 *
 * Served: the board's send allowlist (components/bench_core/bench_core.c: 0x01, 0x03, 0x04, 0x07, 0x08, 0x09, 0x0A,
 * 0x0B, 0x0D, 0x10, 0x1C, 0x1D, 0x3F; 0x40 'V' 00, 'F' FA/FB/32, 'M' 00/31, samyang.md § 6.6), plus 0x40 'P' 38 and
 * 'P' FA except 0x53 (S13 of lens135.c). Every other type known
 * to the 135 is consumed according to its descriptor and counted "unmodelled" (l135_unmodelled), with no
 * reply and no effect. A type with no descriptor blocks the lens until power-off (l135_blocked). An
 * input the model cannot follow without inventing (type outside the table, tiling that overruns the
 * frame) puts it "out of model" (l135_out_of_model): it goes silent, and a test must see it. */
#ifndef LENS135_H
#define LENS135_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* ── Parameters: every delay or deadline is here, with the source of its default value ── */
typedef struct {
    uint64_t loop_us;            /* background loop latency between a received frame and its processing */
    uint64_t boot_us;            /* power-on -> first pass of the background loop */
    uint64_t byte_us;            /* duration of one byte on the line */
    uint64_t lens_cs_tail_us;    /* LENS_CS held high after the last byte */
    uint64_t hs_us;              /* handshake durations */
    uint64_t busy_0x10_us;       /* busy wait of the 0x10 handler */
    uint64_t abort_pause_us;     /* background loop pause on a homing abort */
    uint64_t reply40_us;         /* minimum delay of a 0x40 reply */
    uint64_t wait_0a_us;         /* longest wait for the motors to stop on a 0x0A */
    uint64_t stop_1c_us;         /* deadline of the 0x1C stop */
    uint64_t step_us;            /* deadline of one homing step */
    uint64_t iris_search_max_us; /* deadline of the iris fork search */
    uint64_t homing_pause_us;    /* wait at the head of homing steps 2, 6 and 0x15 */
    uint32_t steps_per_s;        /* slow speed of the focus motor, that of 'F' FB; the fast one is double */
    uint64_t iris_move_us;       /* duration of one iris move (abstract iris motor) */
    uint64_t iris_search_us;     /* duration of the iris fork search */
    int32_t  fork_low;           /* focus fork edge, going down (steps, after homing) */
    int32_t  fork_high;          /* the same edge, going up */
    int32_t  home_edge;          /* the position homing assigns to the falling edge of the fork */
    int32_t  initial_position;   /* mechanical position at model start (steps, after homing) */
    bool     hs_in_high;         /* level of the input line read at handshake step 3 (protocol.md § 2) */
} l135_params_t;

void l135_params_default(l135_params_t *p);

/* ── Emitted faults, set by the test ── */
typedef struct {
    bool     silent;          /* the lens emits nothing */
    uint64_t delay_us;        /* every class 2/3 reply leaves that much later */
    uint16_t truncate_after;  /* every class 2/3 reply is cut after k bytes (0: no) */
    bool     frozen_position; /* the focus motor is driven but the position stays where it is */
} l135_faults_t;

/* ── Physical inputs set by the test ── */
typedef struct {
    bool button;              /* barrel button pressed: offset 64 of the 0x05, bit 3 */
    bool m2;                  /* Custom switch in the low position, M2; otherwise M1, the high one (S14) */
} l135_inputs_t;

/* ── Outputs on the wire, timestamped ── */
typedef enum { L135_OUT_BYTE, L135_OUT_LENS_CS } l135_out_kind_t;
typedef struct {
    uint64_t        t;
    l135_out_kind_t kind;
    uint8_t         v;        /* byte, or LENS_CS level (1 = high) */
} l135_out_t;

#define L135_OUT_CAP 8192u
#define L135_RX_RING 2048u    /* receive ring: neutral size, no bench fills it */
#define L135_TX_CAP 2048u
#define L135_PAYLOAD_CAP 256u /* buffer of received sub-messages: a frame of 255 bytes at most (protocol.md § 3.2) */

typedef struct {
    l135_params_t p;
    l135_faults_t f;
    l135_inputs_t in;
    uint64_t now;
    uint8_t  custom;              /* the Custom switch configuration (high << 4 | low),
                                     in flash: outside the RAM cleared at power-on, it survives power-off (S13) */

    /* ── power, blocking, out of model ── */
    bool powered;
    bool blocked;                 /* dispatcher blocked (samyang.md § 2.6) */
    bool oom;                     /* out of model */
    const char *oom_why;
    uint32_t unmodelled[256];     /* per type: known types off the list, unmodelled variants */
    const char *unmodelled_why;   /* the last reason */
    uint32_t dropped;             /* replies dropped by the transmit lock (samyang.md § 2.5) */
    uint32_t silenced;            /* frames suppressed by the "silent" fault */
    uint64_t busy_until;          /* the background loop does not run before this instant */

    /* ── pins and link ── */
    bool body_cs, lens_cs, uart_open;
    int  link;                    /* link state: 0 handshake, 10 normal */
    int  hs;                      /* handshake step */
    uint64_t t_hs;

    /* ── reception ── */
    uint8_t  ring[L135_RX_RING];
    uint16_t head, tail;
    int      rx_state;            /* parser state: 9 = valid frame waiting for the dispatcher */
    uint8_t  rx_len_lo, rx_cls, rx_seq, ck_lo, ck_hi;
    uint16_t rx_len, rx_i;
    uint8_t  rx_payload[L135_PAYLOAD_CAP];
    uint64_t t_dispatch;

    /* ── transmission ── */
    uint8_t  txq[L135_TX_CAP];
    uint16_t txq_head, txq_n;
    int      tx_state;            /* transmit task step */
    uint64_t t_tx, tx_hold_until;
    bool     tx_isr;              /* transmit interrupt active */
    uint64_t t_next_byte;
    bool     lock;                /* the transmit lock (samyang.md § 2.5) */
    uint8_t  seq;                 /* the stream sequence (protocol.md § 3.4) */

    /* ── stream and slots ── */
    bool     flow;                /* the stream (samyang.md § 2.1) */
    uint8_t  mask[16];            /* bytes 1 to 16 of the last 0x0A processed */
    uint16_t len05, len06;        /* recomputed layout, type byte included */
    bool     layout_traced;       /* the mask is the traced one: the templates apply */
    int      slot;                /* the current slot (samyang.md § 2.4) */
    bool     slots_on;
    uint64_t t_slot, slot_us;
    bool     got03, got04, send05, send06;
    bool     do_iris, do_frame;

    uint8_t  buf0b;               /* offset 0 of the last 0x0B, echoed by its reply */

    /* ── the Custom switch (S14) ── */
    bool     got08;               /* a 0x08 received */
    bool     old_body;            /* set by the 0x01 at FF 01 00, cleared by bit 0x04 of the 0x08 */
    bool     body08;              /* the last 0x08 carried bit 0x02 or 0x04 */
    uint8_t  pos_up, pos_dn;      /* the configuration of M1 and M2, in RAM */
    bool     sw_mf;               /* offset 62 of the 0x05, bit 1 (MF position) */
    bool     body_af;             /* the body's AF bit, offset 3 of the last 0x04, bit 1 */

    /* ── the ring (S12, S15) ── */
    uint8_t  o60;                 /* offset 60 of the 0x05 */
    int32_t  ring_cnt;            /* the ring counter */
    int32_t  ring_ref;            /* the counter at the last step returned */

    /* ── native aperture (S15) ── */
    bool     ap_on;               /* the mode, at the last 0x03 */
    bool     ap_sync;             /* resynchronisation pending */
    uint8_t  ap_seq;              /* the number of the last 0x03 with bit 0x10 */
    uint8_t  ap_hist_i;           /* the next slot of the history */
    uint16_t ap_hist[4];          /* the latest setpoints */
    bool     ap_zeroed;           /* counter reset to 0 since entry */
    bool     ap_was;              /* the mode, at the previous 0x03 */
    int32_t  ap_idx;              /* the index into the table */
    uint16_t ap_pub;              /* offsets 17-18 of the 0x05 */
    bool     ap_valid;            /* offset 19 of the 0x05, bit 0 */

    /* ── 0x0A ── */
    int      step0a;
    uint64_t t0a;
    uint8_t  req0a[17];

    /* ── 0x40 channel ── */
    uint8_t  buf40[19];           /* reply buffer, shared with the notifications */
    int      reply40;             /* step of the deferred reply */
    uint64_t t40;
    bool     wait40_focus;        /* the reply waits for the motor to stop */
    bool     service, notify, notify_off; /* service mode, notifications armed, 'H'/'L' cut by 'M' 31 */

    /* ── homing ── */
    int      homing;              /* homing step, 0 outside homing */
    uint64_t t_home;
    uint8_t  msg10;               /* offset 0 of the last 0x10 */
    int      iris_tries;          /* iris fork attempts */
    bool     retry_iris, retry_focus; /* a first failure recorded (samyang.md § 3.1) */
    int      mode;                /* 0 before homing, 1 normal mode (S7) */
    int32_t  edge;                /* the position at the last fork edge */
    int32_t  edge_home;           /* the edge taken by homing */
    uint64_t t_iris_search;

    /* ── focus motor ── */
    int64_t  m0;                  /* mechanical position at the start of the current segment */
    uint64_t t_m0;
    int32_t  k;                   /* published position = mechanical + k */
    bool     moving;
    int      dir;                 /* +1 / -1 */
    int32_t  target;              /* during a move: the target, as a mechanical position */
    uint32_t speed;               /* speed: SPEED_SLOW or SPEED_FAST of lens135.c */
    bool     armed;               /* a move armed for the next VD edge */
    int32_t  armed_target;
    uint32_t armed_speed;
    int      pending;             /* 0, 1 = move requested, 2 = stop requested */
    int32_t  pend_target;
    uint32_t pend_speed;
    bool     pi;                  /* fork: true = low side */
    int32_t  published_prev;      /* the position of the previous 0x06 */

    /* ── iris (abstract motor) ── */
    bool     iris_armed, iris_moving;
    uint64_t t_iris_end;
    uint16_t iris_setpoint;       /* offsets 3-4 of the last 0x03 */

    /* ── focus jobs ── */
    int      job1d, job1c;
    uint8_t  msg1d[5];
    uint64_t t1c;
    bool     ack1d, ack1c;

    /* ── outputs ── */
    l135_out_t out[L135_OUT_CAP];
    uint32_t   out_head, out_n;
} l135_t;

/* ── API ── */
void l135_init(l135_t *l, const l135_params_t *p);   /* unpowered, clock at 0 */
void l135_power(l135_t *l, uint64_t t, bool on);      /* power-on (initial RAM) or power-off */
/* "Lens left powered" fault (samyang.md § 2.7): the link was established long ago, it
 * will not raise LENS_CS again; the stream is `flow` (the board's mask), service mode is `service`. */
void l135_start_powered(l135_t *l, uint64_t t, bool flow, bool service);
void l135_body_cs(l135_t *l, uint64_t t, bool high);
void l135_byte(l135_t *l, uint64_t t, uint8_t b);     /* one byte received (end of its last bit) */
void l135_vd(l135_t *l, uint64_t t);                  /* one VD edge */
/* A ring edge at t; `up`: the ring counter advances (offset 60 at 01), otherwise goes back (FF). Offset 60
 * is set only if the switch position is configured AF; cleared by the next 0x04 (S12). The counter
 * advances in every position; native aperture reads it (S15). */
void l135_ring_edge(l135_t *l, uint64_t t, bool up);
void l135_advance(l135_t *l, uint64_t t);             /* runs the model up to t */
uint64_t l135_next_event(const l135_t *l);            /* next instant at which the model acts on its own */
bool l135_out(l135_t *l, l135_out_t *o);              /* next output, in order */

bool l135_blocked(const l135_t *l);
bool l135_out_of_model(const l135_t *l);
uint32_t l135_unmodelled(const l135_t *l, uint8_t type);
int32_t l135_position(const l135_t *l);               /* published position, for the fault tests */

#endif
