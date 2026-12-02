# The led component: the status LED (bsk_led.h).
# pins.h is private to PHY, hence ../phy.
idf_component_register(
    SRCS "led.c" "led_board.c"
    INCLUDE_DIRS "../../include"
    PRIV_INCLUDE_DIRS "../phy"
    PRIV_REQUIRES session driver esp_timer)

bsk_warnings(${COMPONENT_LIB})   # the project warning policy, 4_Firmware/CMakeLists.txt
