/* The board's HOST layer (components/host/host.c, included as is) plus one setter for test_host: the last seq it
 * allocated, set by the test, so that its wraparound after 2^32 − 1 commands is played without submitting them
 * (t_seq_wrap). Nothing else is added: test_host compiles this file in place of host.c (sim/test/programs.sh). */
#include "../../components/host/host.c"

void host_seq_set(uint32_t seq);
void host_seq_set(uint32_t seq) { h.seq = seq; }
