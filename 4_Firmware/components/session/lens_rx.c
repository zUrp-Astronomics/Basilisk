/* The only decoder of received lens frames, and the publication of their validity; the field
 * contract is in lens_rx.h. */
#include "lens_rx.h"

#include <string.h>

#include "bsk_contract.h"
#include "bsk_flow.h"

/* Type plus 0x05 data offsets 0..27, including nominal focal length. */
#define MIN05          29u
#define MIN06          12u    /* Type plus 0x06 data offsets 0..10, including limits. */
#define MIN07          4u     /* Type plus 0x07 data offsets 0..2, the short identity form. */
/* Type plus aperture-range fields and one additional byte in the 0x08 reply. */
#define MIN08          6u
#define MIN10          2u     /* Type plus homing-result byte. */
/* Keep requested focus targets away from reported mechanical stops: a Sony goto stalls after
 * reaching a stop. Apply the margin at decode time so commands, marks and all range
 * readers share the same reduced limits. This constrains requests, not independent lens motion. */
#define LIMIT_MARGIN   5

static lens_rx_t pub;
static bool      looping;

const lens_rx_t *lens_rx(void) { return &pub; }

void lens_rx_forget(void)
{
    memset(&pub, 0, sizeof pub);
    looping = false;
}

void lens_rx_loop(void) { looping = true; }

static bool ap_known(uint16_t code) { return code >= BSK_AP_CODE_MIN && code <= BSK_AP_CODE_MAX; }

/* Invalid readback becomes unknown; do not turn it into a plausible value by clamping. */
static uint16_t ap_code(uint8_t lo, uint8_t hi)
{
    uint16_t code = (uint16_t)(lo | hi << 8);
    return ap_known(code) ? code : 0;
}

/* Data offset k maps to msg[k + 1]; msg[0] is the type byte. */
uint8_t lens_rx_frame(const bsk_frame_t *f)
{
    uint8_t type = f->msg[0];
    /* Rejected periodic frames return zero and leave every field untouched, acknowledgements
     * included, so they cannot refresh loss detection or replay stale state in consumers. */
    if ((type == 0x05 || type == 0x06) && (!looping || f->len < (type == 0x05 ? MIN05 : MIN06))) return 0;
    pub.ack1d = pub.ack1c = false;
    if (type == 0x05) {
        pub.have05 = true;
        pub.focal_nominal = (uint16_t)(f->msg[27] | f->msg[28] << 8);
        pub.move = f->len > 61 ? f->msg[61] : 0;
        pub.ap = ap_code(f->msg[1], f->msg[2]);
        pub.ap_ring = f->msg[20] & 0x01 ? ap_code(f->msg[18], f->msg[19]) : 0;
        /* Trailing bytes are valid for this 0x05 only. */
        pub.have62 = pub.have64 = pub.have66 = false;
        if (f->len > 63) {
            pub.have62 = true;
            pub.o62 = f->msg[63];
        }
        if (f->len > 65) {
            pub.have64 = true;
            pub.o64 = f->msg[65];
        }
        if (f->len > 67) {
            pub.have66 = true;
            pub.o66 = f->msg[67];
        }
    } else if (type == 0x06) {
        pub.have06 = true;
        pub.pos = (uint16_t)(f->msg[3] | f->msg[4] << 8);
        pub.fmin = (int32_t)(f->msg[8] | f->msg[9] << 8) + LIMIT_MARGIN;
        pub.fmax = (int32_t)(f->msg[10] | f->msg[11] << 8) - LIMIT_MARGIN;
        /* Signed arithmetic plus the inward margin makes fmin <= fmax sufficient: a range
         * extending outside 0..65535 after tightening is necessarily empty. */
        pub.lim = pub.fmin <= pub.fmax;
        if (!pub.lim) pub.fmin = pub.fmax = 0;
        pub.rx06++;
        /* Two-byte acknowledgements follow the complete 0x06 message. */
        for (size_t i = BSK_FLOW_LEN06; i + 1 < f->len; i += 2) {
            pub.ack1d = pub.ack1d || f->msg[i] == 0x1D;
            /* Recognize 1C regardless of its data byte: the 135 uses 00 and the documented
             * Tamron stream uses 01. */
            pub.ack1c = pub.ack1c || f->msg[i] == 0x1C;
        }
    }
    return type;
}

void lens_rx_stale(uint8_t type)
{
    if (type == 0x06) {
        pub.have06 = pub.lim = false;
        pub.pos = 0;
        pub.fmin = pub.fmax = 0;
        return;
    }
    pub.have05 = pub.have62 = pub.have64 = false;
    pub.move = 0;
    pub.ap = 0;
}

bool lens_rx_full(const bsk_frame_t *r)
{
    uint8_t t = r->msg[0];
    return r->len >= (t == 0x07 ? MIN07 : t == 0x08 ? MIN08 : t == 0x10 ? MIN10 : 1u);
}

void lens_rx_id(const bsk_frame_t *r)
{
    pub.have_id = true;
    pub.id[0] = r->msg[1];
    pub.id[1] = r->msg[2];
    pub.id[2] = r->len >= 12 ? r->msg[10] : r->msg[3];
    pub.id[3] = r->len >= 12 ? r->msg[11] : 0;
    if (r->len >= 12) pub.lens_type2 = (uint16_t)(r->msg[10] | r->msg[11] << 8);
}

void lens_rx_08(const bsk_frame_t *r)
{
    if (r->len >= 3) pub.id[4] = r->msg[1];
    if (r->len < MIN08) return;
    pub.have08 = true;
    pub.ap_min = ap_code(r->msg[1], r->msg[2]);
    pub.ap_max = ap_code(r->msg[3], r->msg[4]);
    /* Zero denotes an invalid aperture code; a zero maximum also fails the min/max ordering check
     * when the minimum is valid. */
    if (!pub.ap_min || pub.ap_min > pub.ap_max) {
        pub.have08 = false;
        pub.ap_min = pub.ap_max = 0;
    }
}

/* NAME_OFF indexes msg including its type byte; NAME_MAX is the name capacity without its NUL.
 * Reject quotes and non-printable bytes because HOST embeds this name in quoted protocol fields. */
#define NAME_OFF 2
#define NAME_MAX (BSK_LENS_NAME_SIZE - 1)
_Static_assert(NAME_MAX < sizeof pub.name, "a name of NAME_MAX bytes and its zero fit in pub.name");
static bool name_3f(const uint8_t *msg, size_t len)
{
    size_t i, k;
    pub.name[0] = '\0';
    for (i = NAME_OFF; i < len && i < NAME_OFF + NAME_MAX && msg[i]; i++)
        if (msg[i] < 0x20 || msg[i] > 0x7E || msg[i] == '"') return false;
    k = i - NAME_OFF;                               /* At most NAME_MAX. */
    while (k && msg[NAME_OFF + k - 1] == ' ') k--;
    memcpy(pub.name, msg + NAME_OFF, k);
    pub.name[k] = '\0';
    return k > 0;
}

bool lens_rx_name(const bsk_frame_t *r) { return name_3f(r->msg, r->len); }

bool lens_rx_home_failed(const bsk_frame_t *r) { return r->msg[1] == 0x01; }
