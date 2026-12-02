# The phy component: frames, signals, rails and the XDETECT interlock of the mount (bsk_phy.h).
# phy_common.c is shared by the board PHY and the simulator; phy.c is the ESP-IDF adapter.
idf_component_register(
    SRCS "phy.c" "phy_common.c"
    INCLUDE_DIRS "../../include"
    PRIV_INCLUDE_DIRS "."
    PRIV_REQUIRES driver esp_timer)

bsk_warnings(${COMPONENT_LIB})   # the project warning policy, 4_Firmware/CMakeLists.txt
