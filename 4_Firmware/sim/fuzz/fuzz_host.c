/* The rogue host, the host-line target: the scenario engine of fuzz_session.c, with the real HOST layer
 * (components/host/host.c) between the bench and SESSION. What changes, the caller contract of bsk_host_line the bench
 * keeps, the case format and its own oracles: at the head of fuzz_session.c and of rogue_host.c. */
#define FZ_HOST 1
#include "fuzz_session.c"
