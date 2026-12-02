/* Message layout of the flow, the class-1 loop (7_Docs/E-Mount/protocol.md § 3.3): the on-wire length, type byte
 * included, of the 0x04 the board sends (protocol.md § 7.4) and of the 0x06 the lens returns (§ 7.6). Beyond that
 * length, in the same frame, come the messages attached to them: after the 0x04, a goto's 0x1D target
 * (bsk_txn_attach); after the 0x06, the lens acknowledgements (§ 7.6.1; 7_Docs/E-Mount/samyang.md § 4.4).
 *
 * A protocol fact, owned by neither the unit that builds the message nor the one that reads it: TRANSACTION
 * (bsk_txn.h, the loop), SESSION (lens_rx.c, where the acknowledgements sit) and the journal (journal.c, what LOG ON
 * omits) read it here. The 40-byte 0x06 is the layout requested by init's 0x0A (init.c, INIT0A); another 0x0A would
 * change its length.
 *
 * A leaf with no includes, so each layer reads it without pulling in another (the journal, called by TRANSACTION,
 * does not include bsk_txn.h). bench_core's allowlist (listed_size) keeps its own 0x04 size on purpose: an
 * independent wire rule that must be able to catch a builder error. */
#ifndef BSK_FLOW_H
#define BSK_FLOW_H

#define BSK_FLOW_LEN04 14u     /* loop 0x04, sent */
#define BSK_FLOW_LEN06 40u     /* 0x06, received */

#endif
