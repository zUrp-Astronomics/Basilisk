/* Asynchronous board mark storage: one uint32_t per key in the NVS mark namespace. SESSION
 * defines keys and value encoding; storage treats both as opaque. Request, result and NVS-state
 * access belong to the session task. */

/* Queue reads as well as writes so SESSION does not wait on NVS's lock behind a flash operation.
 * FIFO service ensures a read after a successful write to the same key observes it. */
#ifndef BSK_STORE_H
#define BSK_STORE_H

#include <stdbool.h>
#include <stdint.h>

#define BSK_STORE_KEY_MAX 16u   /* Includes NUL: NVS keys allow 15 characters; mark keys use 13. */

/* SESSION's write-result deadline from submission. If the result has not been observed by then,
 * report E_STORE; this does not cancel the write. A later result is still consumed and can
 * update the published mark. This is a response policy, not a measured upper bound on flash
 * latency. */
#define BSK_STORE_WRITE_MS 2000u

/* Read, write or delete the value of one key. */
typedef enum { BSK_STORE_GET, BSK_STORE_PUT, BSK_STORE_DEL } bsk_store_op_t;

/* The result of one request, returned by bsk_store_result with its op and key. */
typedef struct {
    bsk_store_op_t op;
    char           key[BSK_STORE_KEY_MAX];
    /* GET found a value; PUT/DEL completed, including deletion of an absent key. */
    bool           ok;
    bool           err;      /* Failed GET: true for a read error, false for an absent key. */
    uint32_t       value;    /* Value from a successful GET. */
} bsk_store_res_t;

/* NVS startup outcome, fixed until reboot and exposed by DEBUG: healthy; erased and successfully
 * reinitialized; or initialization/recovery failed. Erasing loses saved marks. The board
 * continues after failure; this status is not a live health check of later operations. */
typedef enum { BSK_STORE_NVS_OK, BSK_STORE_NVS_ERASED, BSK_STORE_NVS_BROKEN } bsk_store_nvs_t;

/* Initialize NVS and the storage worker before bsk_session_init. */
void bsk_store_init(void);

/* Name of the task bsk_store_init creates, by which DEBUG finds it (components/host/host_usb.c).
 * A macro, so the simulated store has nothing to implement. */
#define BSK_STORE_TASK "store"

/* The NVS startup outcome set by bsk_store_init. */
bsk_store_nvs_t bsk_store_nvs(void);

/* Submit without waiting; value is used for PUT. False means nothing was submitted: the queue
 * was full, or the key has BSK_STORE_KEY_MAX characters or more. */
bool bsk_store_request(bsk_store_op_t op, const char *key, uint32_t value);

/* Return the next result in submission order, or false if none is available. Each accepted
 * request produces one result while the worker continues running. */
bool bsk_store_result(bsk_store_res_t *r);

#endif
