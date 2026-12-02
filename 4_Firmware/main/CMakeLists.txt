# The main component: app_main, the SESSION task (main.c).
idf_component_register(
    SRCS "main.c"
    PRIV_REQUIRES phy bench_core txn session host journal store led sensor esp_timer freertos)

bsk_warnings(${COMPONENT_LIB})   # the project warning policy, 4_Firmware/CMakeLists.txt
