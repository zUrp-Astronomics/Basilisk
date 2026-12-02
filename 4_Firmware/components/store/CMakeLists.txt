# The store component: the marks in NVS (bsk_store.h).
idf_component_register(
    SRCS "store.c"
    INCLUDE_DIRS "../../include"
    PRIV_REQUIRES nvs_flash)

bsk_warnings(${COMPONENT_LIB})   # the project warning policy, 4_Firmware/CMakeLists.txt
