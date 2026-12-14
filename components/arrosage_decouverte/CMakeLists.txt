idf_component_register(
    SRCS "decouverte.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_timer nvs_flash
    PRIV_REQUIRES lwip freertos esp_common
)
