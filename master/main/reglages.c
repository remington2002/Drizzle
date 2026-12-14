#include "reglages.h"

#include "esp_log.h"
#include "nvs.h"

static const char *TAG = "reglages";

#define NVS_ESPACE "drizzle_cfg"
#define NVS_CLE_MAJ_AUTO "maj_auto"

static bool s_maj_auto = true;

esp_err_t reglages_demarrer(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_ESPACE, NVS_READONLY, &h) != ESP_OK) {
        ESP_LOGI(TAG, "aucun reglage enregistre : valeurs par defaut");
        return ESP_OK;
    }
    uint8_t v = 1;
    if (nvs_get_u8(h, NVS_CLE_MAJ_AUTO, &v) == ESP_OK) {
        s_maj_auto = (v != 0);
    }
    nvs_close(h);
    ESP_LOGI(TAG, "mise a jour automatique : %s", s_maj_auto ? "activee" : "desactivee");
    return ESP_OK;
}

bool reglages_maj_auto(void)
{
    return s_maj_auto;
}

esp_err_t reglages_definir_maj_auto(bool actif)
{
    if (actif == s_maj_auto) {
        return ESP_OK;
    }
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_ESPACE, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "NVS indisponible : %s", esp_err_to_name(err));
        return err;
    }
    err = nvs_set_u8(h, NVS_CLE_MAJ_AUTO, actif ? 1 : 0);
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    if (err == ESP_OK) {
        s_maj_auto = actif;
        ESP_LOGW(TAG, "mise a jour automatique %s", actif ? "activee" : "desactivee");
    }
    return err;
}
