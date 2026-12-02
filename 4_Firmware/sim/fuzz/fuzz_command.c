/* The secondary harness of the host-line target (beside fuzz_host): the scenario engine of fuzz_session.c, plus
 * arbitrary bsk_cmd_t (O_CMDX) submitted to bsk_session_command, op outside the enumeration and any arg. Judged on P1,
 * P2, P3, P5 and ACK; its oracles are those of fuzz_session.c. A finding here is a hole only if a host line leads to
 * it: components/host/host.c submits only the ops of the enumeration, and for CMD_LENS_CUSTOM an arg of -1 or 0x00 to
 * 0x22. */
#define FZ_COMMAND 1
#include "fuzz_session.c"
