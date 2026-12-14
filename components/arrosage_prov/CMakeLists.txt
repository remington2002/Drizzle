idf_component_register(
    SRCS "prov.c" "prov_validation.c" "prov_scan.c" "bouton.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_wifi nvs_flash esp_http_server esp_netif arrosage_config arrosage_dns arrosage_led
    PRIV_REQUIRES efuse esp_hw_support esp_timer driver
    EMBED_TXTFILES "www/prov.html"
)
