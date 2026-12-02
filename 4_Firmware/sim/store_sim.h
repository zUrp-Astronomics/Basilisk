/* The in-memory mark store, for the host tests: sim/store_sim.c implements include/bsk_store.h; what this header
 * declares is reserved for the tests.
 *
 * Same interface as the board's store (components/store/store.c), without a task: an operation is done when requested,
 * its result waits for bsk_store_result, in order. With `hold`, requests wait for store_sim_flush, which does them in
 * order, as the board's store task would do them later: a read returns what is stored when it is done. Values survive
 * sessions; store_sim_reset erases them. */
#ifndef STORE_SIM_H
#define STORE_SIM_H

#include <stdbool.h>
#include <stdint.h>

#include "bsk_store.h"

typedef struct {
    bool     refuse;      /* the queue is full: bsk_store_request refuses every request */
    bool     fail;        /* PUT and DEL fail (ok false), nothing changes */
    bool     fail_get;    /* GET fails on an error (ok false, err true), stored or not */
    bsk_store_nvs_t nvs;  /* what bsk_store_nvs returns; healthy after store_sim_reset */
    bool     hold;        /* requests wait for store_sim_flush */
    uint32_t requests;    /* requests accepted since store_sim_reset */
    uint32_t writes;      /* PUT and DEL accepted since store_sim_reset */
} store_sim_t;

extern store_sim_t g_store_sim;

/* Everything erased, failures removed, counters at zero. */
void store_sim_reset(void);

/* The pending requests (hold), done in order; their results wait for bsk_store_result. */
void store_sim_flush(void);

/* What is stored under `key`, bypassing the queue: false if nothing. */
bool store_sim_peek(const char *key, uint32_t *v);

/* Stores `v` under `key` bypassing the queue: a mark already stored, as a boot reads it back. */
void store_sim_poke(const char *key, uint32_t v);

#endif
