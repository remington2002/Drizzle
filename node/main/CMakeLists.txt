idf_component_register(
    SRCS "main.c" "appairage_noeud.c"
    INCLUDE_DIRS "."
    REQUIRES arrosage_common arrosage_sensor arrosage_prov arrosage_wifi arrosage_mqtt arrosage_led
             arrosage_decouverte
             nvs_flash esp_wifi esp_netif esp_event esp_http_client json
    PRIV_REQUIRES efuse esp_hw_support bootloader_support esp_driver_usb_serial_jtag
)
