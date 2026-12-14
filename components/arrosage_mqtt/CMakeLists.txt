idf_component_register(
    SRCS "mqtt_noeud.c"
    INCLUDE_DIRS "include"
    REQUIRES arrosage_led arrosage_prov nvs_flash
    PRIV_REQUIRES mqtt esp_timer
)
