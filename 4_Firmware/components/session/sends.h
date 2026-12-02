/* The send budget of a one-shot message, private to SESSION: init.c (the init requests that a second
 * send cannot change) and motion.c (a goto's 0x1D, the watched 0x1C). One rule for all of them
 * (7_Docs/PROTOCOL.md § 3, `* resend`). The 0x01 and the soft reset have their own tries (TRIES01,
 * init.c). */
#ifndef BSK_SESSION_SENDS_H
#define BSK_SESSION_SENDS_H

/* Sends of one message in total, the first included. */
#define SENDS          3

#endif
