# PARLIO RX capture: only targets with a PARLIO RX unit (as the bridge's
# CONFIG_USBIP_VIRTUAL_LOGIC_ANALYZER); an empty component elsewhere (S3).
if(NOT (IDF_TARGET STREQUAL "esp32p4" OR IDF_TARGET STREQUAL "esp32s31"))
    idf_component_register()
    return()
endif()

idf_component_register(
    SRCS "logic_capture.c"
    INCLUDE_DIRS "include"
    REQUIRES driver esp_driver_gpio esp_driver_parlio esp_mm
)
