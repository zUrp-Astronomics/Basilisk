# The session component: SESSION, the lens session supervisor, and its units (bsk_session.h).
idf_component_register(
    SRCS "session.c" "lens_rx.c" "still.c" "motion.c" "drive.c" "ring.c" "mark.c" "cmd.c" "init.c" "restore.c"
    INCLUDE_DIRS "../../include"
    PRIV_REQUIRES txn phy journal store)
