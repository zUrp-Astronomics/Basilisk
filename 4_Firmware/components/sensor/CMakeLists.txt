# The sensor component: the board's SHT40 (bsk_sensor.h).
# pins.h is private to PHY, hence ../phy.
idf_component_register(
    SRCS "sht40.c" "sensor_board.c"
    INCLUDE_DIRS "../../include"
    PRIV_INCLUDE_DIRS "../phy" "."
    PRIV_REQUIRES driver esp_timer)

bsk_warnings(${COMPONENT_LIB})   # the project warning policy, 4_Firmware/CMakeLists.txt
