#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

/** Version du schema de configuration. A incrementer a chaque changement incompatible. */
#define CONFIG_SCHEMA_VERSION 1

/** Bornes de l'intervalle de reveil, en secondes (5 min .. 60 min). */
#define CONFIG_INTERVALLE_MIN_S    300
#define CONFIG_INTERVALLE_MAX_S    3600
#define CONFIG_INTERVALLE_DEFAUT_S 1800

/** Configuration d'un pot : espece, seuils, cadence. En pourcentage 0-100. */
typedef struct {
    uint16_t seuil_arrosage; /* arroser si humidite < seuil_arrosage */
    uint16_t seuil_arret;    /* arreter des que humidite >= seuil_arret */
    uint16_t intervalle_reveil_s;
    /* 16 bits, pas 8 : un catalogue de kit vendu depasse vite 255 especes, et
       un id tronque designerait une AUTRE plante -- donc d'autres seuils. */
    uint16_t espece_id;
} pot_config_t;

/** Verifie la coherence d'une configuration. ESP_OK ou ESP_ERR_INVALID_ARG. */
esp_err_t config_valider(const pot_config_t *c);

/** Retourne une configuration par defaut valide. */
void config_defaut(pot_config_t *out);

/** Charge la configuration depuis la NVS. Ecrit le defaut si absente. */
esp_err_t config_load_pot(pot_config_t *out);

/** Sauvegarde la configuration en NVS apres validation. */
esp_err_t config_save_pot(const pot_config_t *in);

/** Exporte en JSON versionne. buf_len doit couvrir la sortie (256 suffit). */
esp_err_t config_export_json(const pot_config_t *in, char *buf, size_t buf_len);

/** Importe un JSON versionne. Rejette une version de schema inconnue. */
esp_err_t config_import_json(const char *json, size_t len, pot_config_t *out);
