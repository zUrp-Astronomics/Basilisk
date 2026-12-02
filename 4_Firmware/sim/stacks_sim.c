/* bsk_host_stacks and bsk_host_heap (include/bsk_host.h) for the host programs that compile host.c, except test_host
 * (sim/test/programs.sh).
 *
 * The stack margins and heap of `DEBUG`: on the host, no task, no measured stack, no board heap. test_host sets its
 * own to check their place in the line. */
#include "bsk_host.h"

void bsk_host_stacks(bsk_host_stacks_t *s) { *s = (bsk_host_stacks_t){0}; }

/* The heap of `DEBUG`: on the host, no board heap; constant values, which test_host135 reads in their place. */
void bsk_host_heap(bsk_host_heap_t *m) { *m = (bsk_host_heap_t){.free_now = 200000, .free_min = 150000}; }
