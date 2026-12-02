/* bench_core, the send allowlist: the last barrier between the firmware and the lens. Every frame
 * the board transmits passes through bsk_bench_send, and bench_core is the only caller of
 * bsk_phy_send (checked by sim/test/send_guard.sh). Anything not listed here is refused.
 * Messages must exactly tile the frame using the allowlisted lengths: otherwise the lens could
 * decode a different message boundary.
 * An allowlist is required because service commands can write lens flash; unknown Samyang
 * message types can also stall dispatch until power is removed.
 * Service-command effects and the explicit Custom-switch exception are documented in
 * 7_Docs/E-Mount/samyang.md, sections 6.3 and 7.2-7.4. Those sections also state the limits of
 * the firmware analysis. */
#include "bsk_bench_core.h"

#include <stddef.h>

static uint32_t refused;

/* Service channel: [0x40][Main][Sub][16 data bytes].
 * For a recognized Samyang lens, allow firmware-version query V/00 (also enters service mode on
 * the 14-24), focus read F/FA, bounded focus command F/FB (reply when stationary), focus homing
 * F/32 (completed by standard 10/00), and service/notification setup M/00 or M/31 (M/31 also
 * stops H/L notifications).
 * The firmware analysis cited in samyang.md sections 6.3 and 7.2-7.3 found no nonvolatile writes
 * in these handlers for the examined models, regardless of payload.
 * All other commands are denied here. P has a model-specific exception below. In particular,
 * X/34 changes a flash update flag and can reboot into the bootloader; other F, I, J, K, P and Z
 * handlers can write flash. */
static bool svc_allowed(char main_cmd, uint8_t sub)
{
    switch (main_cmd) {
    case 'V': return sub == 0x00;
    case 'F': return sub == 0xFA || sub == 0xFB || sub == 0x32;
    case 'M': return sub == 0x00 || sub == 0x31;
    default: return false;
    }
}

/* Flash-write exception, decided by the author: Custom-switch configuration on the declared
 * Samyang AF 135 (BSK_BENCH_SAMYANG135, LensType2 8). The same commands have unreviewed
 * semantics on other models. The analysis covers firmware 1.06; this gate does not distinguish
 * 1.05 (accepted limitation). See samyang.md sections 5.2, 6.3 and 7.2-7.4.
 * P/38 writes d = 0x30 + (upper << 4 OR lower), with each switch position 0 (APERTURE), 1 (AF)
 * or 2 (MF). Match the lens validation on the byte-sized result d - 0x30.
 * P/FA reads the configuration but also changes RAM state: data 0x53 selects MTF mode, altering
 * F/FB replies, and is denied; other values select JIG mode and clear that flag.
 * Other P subcommands are denied, including flash-writing 0x11 and 0x31-0x37. Only the first
 * data byte is inspected because these two 135 handlers ignore the remaining 15 bytes. */
static bool svc135_allowed(char main_cmd, uint8_t sub, uint8_t data)
{
    uint8_t v = (uint8_t)(data - 0x30);
    if (main_cmd != 'P') return false;
    if (sub == 0xFA) return data != 0x53;
    return sub == 0x38 && (v >> 4) < 3 && (v & 0x0F) < 3;
}

static bool svc_ok(const uint8_t *m, bsk_bench_lens_t lens)
{
    if (lens != BSK_BENCH_SAMYANG && lens != BSK_BENCH_SAMYANG135) return false;
    if (svc_allowed((char)m[1], m[2])) return true;
    return lens == BSK_BENCH_SAMYANG135 && svc135_allowed((char)m[1], m[2], m[3]);
}

/* Lengths include the type byte and follow the lens receive tables described in samyang.md.
 * Accepted exception for standard 0x09: on the V-AF 24 it can indirectly clear an EEPROM
 * accessory flag that an accessory set. Denying it would prevent initialization (samyang.md
 * sections 1.3 and 7.2, note 4). */
static uint8_t listed_size(uint8_t t)
{
    switch (t) {
    case 0x01: return 33; case 0x03: return 21; case 0x04: return 14; case 0x07: return 2;
    case 0x08: return 9;  case 0x09: return 5;  case 0x0A: return 17; case 0x0B: return 3;
    case 0x0D: return 2;  case 0x10: return 2;  case 0x1C: return 1;  case 0x1D: return 5;
    case 0x3F: return 2;  case 0x40: return 19;
    default: return 0;
    }
}

static bool allowed(const bsk_frame_t *f, bsk_bench_lens_t lens)
{
    size_t i = 0;
    if (f->len == 0) return false;
    if (f->len > BSK_MSG_MAX) return false;
    while (i < f->len) {
        uint8_t sz = listed_size(f->msg[i]);
        if (sz == 0 || i + sz > f->len) return false;
        if (f->msg[i] == 0x40 && !svc_ok(&f->msg[i], lens)) return false;
        i += sz;
    }
    return true;
}

bsk_err_t bsk_bench_send(const bsk_frame_t *f, bsk_bench_lens_t lens)
{
    if (!allowed(f, lens)) {
        refused++;
        return E_FORBIDDEN;
    }
    return bsk_phy_send(f);
}

uint32_t bsk_bench_refused(void) { return refused; }
