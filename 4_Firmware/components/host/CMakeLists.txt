# The host component: the USB line of 7_Docs/PROTOCOL.md (bsk_host.h).
# host.c and lens_names.c are platform-independent; host_usb.c provides the ESP-IDF transport.
idf_component_register(
    SRCS "host.c" "lens_names.c" "host_usb.c"
    INCLUDE_DIRS "../../include"
    PRIV_REQUIRES session journal led sensor bench_core driver esp_timer esp_app_format)

bsk_warnings(${COMPONENT_LIB})   # the project warning policy, 4_Firmware/CMakeLists.txt
