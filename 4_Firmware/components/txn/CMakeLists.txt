# The txn component: TRANSACTION, the frames exchanged with the lens (bsk_txn.h).
idf_component_register(
    SRCS "txn.c"
    INCLUDE_DIRS "../../include"
    PRIV_REQUIRES bench_core journal)
