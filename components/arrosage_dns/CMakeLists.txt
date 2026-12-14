# Serveur DNS de portail captif (repris de l'exemple ESP-IDF captive_portal,
# licence Unlicense OR CC0-1.0). Il repond a TOUTES les requetes DNS par
# l'adresse du point d'acces : sans lui, le telephone conclut "pas d'Internet"
# et n'ouvre jamais sa fenetre de connexion.
idf_component_register(SRCS "dns_server.c"
                       INCLUDE_DIRS "include"
                       PRIV_REQUIRES esp_netif)
