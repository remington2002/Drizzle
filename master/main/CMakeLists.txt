idf_component_register(
    SRCS "main.c" "broker.c" "http_server.c" "http_page.c" "http_etat.c" "jeton.c" "mqtt_local.c"
         "maj.c" "maj_version.c" "decide.c" "horloge.c"
         "secrets.c" "appairage.c" "pots.c" "reglages.c" "journal.c" "index_especes.c"
    INCLUDE_DIRS "."
    REQUIRES arrosage_common arrosage_auth arrosage_config arrosage_prov arrosage_led arrosage_wifi arrosage_decouverte nvs_flash esp_netif
             esp_event esp_http_server mqtt json esp_http_client esp-tls spiffs app_update esp_https_ota
    EMBED_TXTFILES "index.html" "app.js"
)
