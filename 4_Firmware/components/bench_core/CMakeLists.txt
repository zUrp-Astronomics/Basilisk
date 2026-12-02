# The bench_core component: the allowlist every frame to the lens passes (bsk_bench_core.h).
idf_component_register(
    SRCS "bench_core.c"
    INCLUDE_DIRS "../../include"
    PRIV_REQUIRES phy)
