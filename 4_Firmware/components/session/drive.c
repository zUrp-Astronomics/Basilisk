/* The focus setpoint (drive.h), encoded for TRANSACTION. The AF hold counts only pairs whose 0x03
 * follows the goto submission: a target attached between 0x03 and 0x04 must not lose its first
 * AF-hold pair. */
#include "drive.h"

#include <stdbool.h>
#include <stddef.h>

#include "bsk_txn.h"

#define AF_OFF     12     /* 0x03 data offset, excluding the message type byte. */
#define AF_BIT     0x10
#define AF_FRAMES  30     /* Completed pairs carrying the AF bit after each goto. */

_Static_assert(AF_OFF < BSK_TXN_LOOP03_LEN - 1, "the AF bit is in the 0x03");

static struct {
    uint8_t  af_left;                 /* Remaining completed pairs carrying the AF bit. */
    uint32_t from;                    /* bsk_txn_n03 snapshot at goto submission. */
} d;

static void af_hold(uint8_t pairs)
{
    d.af_left = pairs;
    bsk_txn_loop03(AF_OFF, AF_BIT, pairs ? AF_BIT : 0);
}

/* After each sent pair (bsk_txn_loop_observer). A 0x1D whose pair does not leave stays attached
 * for the next one: an absolute position is resent rather than stopped, since a second send of it
 * changes nothing if the first was received (7_Docs/PROTOCOL.md § 3). */
static void paired(void)
{
    if (d.af_left && bsk_txn_n03() != d.from) af_hold((uint8_t)(d.af_left - 1));
}

void drive_goto(uint16_t target)
{
    uint8_t m[5];
    _Static_assert(sizeof m <= BSK_TXN_ATTACH_MAX, "the 0x1D fits behind the 0x04");
    /* Wire layout: 1D, target low/high, extra, unit plus mode shifted by 6. */
    m[0] = 0x1D;
    m[1] = (uint8_t)target;
    m[2] = (uint8_t)(target >> 8);
    m[3] = 0;
    m[4] = 0;
    bsk_txn_loop_observer(paired);
    bsk_txn_attach(m, sizeof m);
    d.from = bsk_txn_n03();
    af_hold(AF_FRAMES);
}

bool drive_goto_failed(void) { return bsk_txn_attach_failed(); }

bsk_err_t drive_stop(void)
{
    static const uint8_t stop[] = {0x1C};
    /* Withdraw a queued target before stop so it cannot be transmitted afterwards. */
    bsk_txn_attach(NULL, 0);
    af_hold(0);
    return bsk_txn_send(stop, sizeof stop);
}

bool drive_stop_held(uint8_t *place)
{
    *place = bsk_txn_held_place();
    return *place != BSK_TXN_SENT;
}

bool drive_stop_end(uint8_t place, bsk_err_t *e) { return bsk_txn_held_end(place, e); }

void drive_forget(void)
{
    bsk_txn_attach(NULL, 0);
    af_hold(0);
}
