/* The simulated PHY: include/bsk_phy.h implemented over a fake lens (lens_sim.h: the fake 135 or the standard fake
 * lens), on a virtual clock: the wire between the board and the fake lens, and a receiver that returns what bsk_phy.h
 * promises. Compiled by 4_Firmware/run.sh into the benches that play the wire.
 *
 * Board side:
 *   - a transmitted frame = BODY_CS raised, the bytes, BODY_CS lowered, with a 40 µs guard on each side, as on the
 *     board;
 *   - a byte lasts the fake lens's byte_us (750 000 baud, lens_sim_byte_us);
 *   - the reception is the board's (rx_t of components/phy/phy_common.c): each lens byte goes to the stream at its
 *     time, a frame comes up on its last byte, discarded bytes come up as E_FRAMING (before the frame that follows
 *     them, or 20 ms after the last byte received); LENS_CS is only published;
 *   - the board's listening window (bsk_phy.h, bsk_phy_lines): a lens byte enters the reception, and an injected E_BUS
 *     (phy_sim_bus_error) comes up, only while the lines are driven; releasing them, or the cut on a D2 drop, empties
 *     the reception without reporting anything (rx_clear). LENS_CS is published in every case.
 *     Only difference: the board receives bytes in UART blocks, here one by one. */
#ifndef PHY_SIM_H
#define PHY_SIM_H

#include <stddef.h>
#include <stdint.h>

#include "bsk_phy.h"
#include "lens_sim.h"

void     phy_sim_init(lens_sim_t lens, uint64_t t0);
uint64_t phy_sim_now(void);
uint64_t phy_sim_next(void);                       /* next time something happens */
void     phy_sim_run(uint64_t t);                  /* advances everything up to t */
void     phy_sim_raw(const uint8_t *b, size_t n);  /* raw bytes, BODY_CS raised around them (faults) */
void     phy_sim_raw_cs_low(const uint8_t *b, size_t n); /* raw bytes, BODY_CS left low (faults) */
void     phy_sim_vd_edge(void);                    /* one VD edge at the current time */

/* A raw lens transmission, outside the fake 135: LENS_CS raised at the current time (or at the end of the previous
 * injected transmission), one byte every byte_us of the fake lens, LENS_CS dropped lens_cs_tail_us (of the fake lens)
 * after the last. For a transmission the fake lens does not make (malformed, too long, larger than the buffer): play
 * it with the fake lens silent, the two do not interleave. At most 8192 pending outputs (bytes and two edges per
 * transmission), the rest is ignored. Its bytes are received only while the lines are driven (the listening window);
 * its LENS_CS edges, always. */
void     phy_sim_lens_raw(const uint8_t *b, size_t n);

/* The same, transmitted as the Sony FE 24-105 G does: LENS_CS drops with byte n − late, and the last `late` bytes
 * arrive after, one every byte_us. The Sony lowers LENS_CS as soon as its last byte is on the wire, which the board's
 * UART returns only afterwards (7_Docs/E-Mount/protocol.md § 1.4). The count, 40 bytes of 41 received at the drop,
 * comes from a capture of the board against the Sony that is not published. 0 < late ≤ n. */
void     phy_sim_lens_raw_late(const uint8_t *b, size_t n, size_t late);

/* E_BUS (include/bsk_err.h): the hardware errors the board's UART driver signals (FIFO or buffer overflow, framing
 * error, parity, break, see components/phy/phy.c), injected here so the layer above meets them in simulation.
 *   - phy_sim_bus_error: an E_BUS comes up at the current time, and the receive buffer is emptied, as on the board
 *     (the rest of the stream is received like any byte); it carries the buffer's bytes (none if it was empty).
 *     Lines at rest, nothing: the listening window is closed;
 *   - phy_sim_send_bus_error: the next bsk_phy_send transmits nothing and returns E_BUS;
 *   - phy_sim_send_bus_written: the next transmitted frame whose first message is of type `type` goes out like any
 *     frame, then bsk_phy_send returns E_BUS_WRITTEN: the wait for the end of its sending timed out after the write
 *     (components/phy/phy.c). The type picks the frame: a held 0x40 goes out right behind the loop's 0x04. */
void     phy_sim_bus_error(void);
void     phy_sim_send_bus_error(void);
void     phy_sim_send_bus_written(uint8_t type);

/* A frame lost on the wire, or received corrupt, chosen by the test frame by frame (NULL: none). The fake lenses are
 * not changed by it: they transmit and receive what they transmitted and received.
 *   - to_lens, a frame the board transmits: PHY_SIM_LOSE, nothing reaches the lens, and bsk_phy_send returns E_OK (the
 *     board does not know it is lost); PHY_SIM_GARBLE is taken as PHY_SIM_LOSE (the corrupt frame a lens would
 *     receive is unmodelled: the Tamron answers it with a 0x02, which the board does not use);
 *   - !to_lens, a whole frame the reception returns: PHY_SIM_LOSE, it does not come up (its bytes never arrived);
 *     PHY_SIM_GARBLE, an E_FRAMING comes up in its place, at the same time, carrying its bytes, those the board's
 *     reception discards from a frame with a wrong byte (without waiting the 20 ms of silence it might wait: the
 *     error's time is the frame's). */
typedef enum { PHY_SIM_PASS, PHY_SIM_LOSE, PHY_SIM_GARBLE } phy_sim_fate_t;
typedef phy_sim_fate_t (*phy_sim_fault_fn)(bool to_lens, const bsk_frame_t *f);
void     phy_sim_fault(phy_sim_fault_fn fn);

/* D2, the presence contact: its level from the current time on, true = present.
 * It starts "absent", lock set. As on the board (pres_t, components/phy/phy_common.h): a change from "present" to
 * "absent" is the board's interrupt. Lens present, the first arms the 2 ms deadline (D2_DROP_US), which another one
 * before it does not restart; at the deadline, a time of phy_sim_next, D2 is read again: absent, rails cut, TXD,
 * BODY_CS and VD at rest, lock set, drop held for bsk_phy_poll, at that time; present, nothing cut, a BSK_PHY_BOUNCE
 * in the queue. Lens absent (lock set), the cut happens within this very call. An insertion is reported held 300 ms,
 * and lifts the lock. It does not touch the fake lens's power, which the caller controls (lens_sim_power).
 * phy_sim_next does not count the insertion debounce: the bench that sets D2 wakes the simulation 300 ms later. */
void     phy_sim_d2(bool present);

/* The lens mounted before the current time: D2 present, insertion already confirmed, lock lifted, no event. For a
 * test that plays the wire without SESSION (the fake lens, the replay): without it, the lock refuses the VD and the
 * lines, which such a test then drives (bsk_phy_lines(true)) so that BODY_CS and transmissions reach the lens. */
void     phy_sim_mounted(void);

/* A rail's FAULT# (bsk_phy.h, BSK_PHY_FAULT): the board's interrupt, taken at the current time, `active` the level it
 * reads (true: FAULT# at 0). As on the board (fault_edge, components/phy/phy_common.h): a level changed since the last
 * known one is an activation or a release; the same level, at least two edges since — an activation over before it
 * was read (inactive), a release followed by a new activation (active). The changes go into the queue at the current
 * time, with the rail state of phy_sim_wires; activations are counted in bsk_phy_stats.
 * Nothing else changes: nothing is cut, the fake lens knows nothing of it. */
void     phy_sim_rail_fault(bsk_rail_t rail, bool active);

/* The transmitted lines and the rails, as the board commands them, recorded for the tests. The fake lens is not
 * powered by the rails (lens_sim_power). The lines touch the wire as on the board: bsk_phy_vd(0) stops the VD;
 * releasing the lines sets BODY_CS low there, the board's pull-down, and closes the listening window; a D2 drop does
 * both; lines released, bsk_phy_body_cs changes nothing the lens sees (BODY_CS stays low) and bsk_phy_send delivers
 * nothing to it, returns E_OK (TXD is not routed to the UART).
 *   - PHY_SIM_REST: high impedance, pulled down; PHY_SIM_LOW, PHY_SIM_HIGH: driven at that level;
 *   - TXD: high, driven, as soon as the lines are (the UART holds it high at rest);
 *   - BODY_CS: driven low with the lines, then at the level of bsk_phy_body_cs; released, a BODY_CS command does not
 *     drive it, as on the board (output off);
 *   - VD: high while it runs (its low pulses last 60 µs per period), at rest when stopped;
 *   - a rail: on or not, and the time it was last powered on. */
typedef enum { PHY_SIM_REST, PHY_SIM_LOW, PHY_SIM_HIGH } phy_sim_line_t;

typedef struct {
    bool           rail[2];     /* indexed by bsk_rail_t */
    uint64_t       rail_t[2];
    phy_sim_line_t txd, body_cs, vd;
} phy_sim_wires_t;

const phy_sim_wires_t *phy_sim_wires(void);

#endif
