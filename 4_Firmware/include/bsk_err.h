/* The error codes shared by every layer of the firmware, from PHY to HOST. */
#ifndef BSK_ERR_H
#define BSK_ERR_H

/* Errors describe outcomes, not a global recovery policy. Receive errors do not complete
 * requests; missing periodic traffic drives loss detection. The owning state machine decides
 * retries or shutdown. Command rejection, deferred failure and status.last_error are distinct
 * publication channels. */
typedef enum {
    E_OK = 0,
    /* Request deadline expired; also used in motion retry/abandonment journal entries. */
    E_TIMEOUT,
    E_FRAMING,      /* Malformed PHY input, or an undersized initialization/Custom reply. */
    E_REJECTED,     /* Reserved; not produced. */
    /* PHY UART or event-loss error, or a transmit that failed before writing anything; may
     * propagate through bench_core and TRANSACTION. */
    E_BUS,
    E_STALL,        /* Motion failed to progress or settle within its allowed time. */
    /* Motion target or mark lacks valid bounds or lies outside them; also a Custom argument
     * outside its domain. */
    E_LIMIT,
    E_HOME_FAILED,  /* Explicit homing failure reported by the lens, handled by SESSION. */
    E_IDENTITY,     /* Reserved; not produced. */
    E_FORBIDDEN,    /* Rejected by the bench_core transmit gate. */
    /* Operation unavailable while busy, including homing, storage admission or a full
     * transaction held queue. */
    E_BUSY,
    /* Session loss: terminal recovery exhaustion or cancellation of an operation when leaving
     * READY after loss. */
    E_LOST,
    /* Cancelled motion/session operation, or a held transaction aborted when the loop stops; may
     * be returned as ACK_FAILED. */
    E_ABORTED,
    E_NOCAP,        /* Operation or capability not supported by SESSION. */
    E_STORE,        /* Mark write failed or missed its completion deadline. */
    /* Custom reply correlation is unsafe after a Custom timeout or an E_BUS_WRITTEN transmit;
     * cleared by rail shutdown. */
    E_DESYNC,
    /* Transmit failed after its bytes were written: the frame may have left and a reply may
     * still arrive (bsk_phy.h). The host sees the same `bus` token as E_BUS. */
    E_BUS_WRITTEN,
} bsk_err_t;

#endif
