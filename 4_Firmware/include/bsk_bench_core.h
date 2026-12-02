/* Mandatory transmit filter immediately above PHY and the only caller of its send
 * (sim/test/send_guard.sh). Protocol drivers submit through this gate; the allowlist is
 * implemented in components/bench_core/bench_core.c. */
#ifndef BSK_BENCH_CORE_H
#define BSK_BENCH_CORE_H

#include <stdbool.h>
#include <stdint.h>

#include "bsk_err.h"
#include "bsk_phy.h"

/* Unconditional runtime gate, with no switch to bypass it. bench_core.c owns the message sizes,
 * the service permissions and the documented exceptions, among them the Custom-switch write
 * admitted for the Samyang AF 135 only. Unknown messages and oversized payloads are rejected.
 * What each subcommand does, and the map of lens writes: 7_Docs/E-Mount/samyang.md § 6.3 and § 7.2. */

/* Caller-supplied lens classification for the 0x40 gate. SAMYANG135 denotes LensType2 8;
 * out-of-range enum values close the service channel like OTHER. */
typedef enum {
    BSK_BENCH_OTHER = 0,       /* No 0x40 service access. */
    BSK_BENCH_SAMYANG = 1,     /* Generic Samyang service allowlist. */
    BSK_BENCH_SAMYANG135 = 2,  /* Also permits the Custom-switch configuration exception. */
} bsk_bench_lens_t;

/* Send only if every message passes the gate for the lens the caller declares. E_FORBIDDEN means
 * nothing was emitted and the refusal counter increased. Otherwise return PHY's result unchanged:
 * E_OK, E_BUS (nothing written) or E_BUS_WRITTEN (the frame may have left; bsk_phy.h). */
bsk_err_t bsk_bench_send(const bsk_frame_t *f, bsk_bench_lens_t lens);

/* Refusals since boot, counted as well as returned to the caller. */
uint32_t bsk_bench_refused(void);

#endif
