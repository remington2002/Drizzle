#include "reglages.h"

#include "esp_log.h"
#include "nvs.h"

static const char *TAG = "reglages";

#define NVS_ESPACE "drizzle_cfg"
#define NVS_CLE_MAJ_AUTO "maj_auto"
#define NVS_CLE_MAJ_JOURS "maj_jours"
#define NVS_CLE_MAJ_HEURE "maj_heure"

/* Par defaut : tous les jours a 4 h du matin. Personne ne regarde son boitier
   a quatre heures, et une verification de mise a jour qui tombe la nuit ne
   ralentit rien de ce qui compte. */
#define DEFAUT_JOURS 0x7F
#define DEFAUT_HEURE 4

static bool s_maj_auto = true;
static uint8_t s_maj_jours = DEFAUT_JOURS;
static uint8_t s_maj_heure = DEFAUT_HEURE;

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
    uint8_t jours = DEFAUT_JOURS;
    if (nvs_get_u8(h, NVS_CLE_MAJ_JOURS, &jours) == ESP_OK && jours <= 0x7F) {
        s_maj_jours = jours;
    }
    uint8_t heure = DEFAUT_HEURE;
    if (nvs_get_u8(h, NVS_CLE_MAJ_HEURE, &heure) == ESP_OK && heure < 24) {
        s_maj_heure = heure;
    }
    nvs_close(h);
    ESP_LOGI(TAG, "mise a jour : %s, jours 0x%02X, %u h",
             s_maj_auto ? "activee" : "desactivee", (unsigned)s_maj_jours,
             (unsigned)s_maj_heure);
    return ESP_OK;
}

/* Ecriture commune : une seule fonction, parce que trois reglages ranges dans
   trois copies du meme code finissent toujours par diverger. */
static esp_err_t enregistrer(const char *cle, uint8_t valeur)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_ESPACE, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "NVS indisponible : %s", esp_err_to_name(err));
        return err;
    }
    err = nvs_set_u8(h, cle, valeur);
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err;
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
    esp_err_t err = enregistrer(NVS_CLE_MAJ_AUTO, actif ? 1 : 0);
    if (err == ESP_OK) {
        s_maj_auto = actif;
        ESP_LOGW(TAG, "mise a jour automatique %s", actif ? "activee" : "desactivee");
    }
    return err;
}

uint8_t reglages_maj_jours(void)
{
    return s_maj_jours;
}

esp_err_t reglages_definir_maj_jours(uint8_t masque)
{
    if (masque > 0x7F) {
        return ESP_ERR_INVALID_ARG;
    }
    if (masque == s_maj_jours) {
        return ESP_OK;
    }
    esp_err_t err = enregistrer(NVS_CLE_MAJ_JOURS, masque);
    if (err == ESP_OK) {
        s_maj_jours = masque;
        ESP_LOGW(TAG, "jours de verification : 0x%02X", (unsigned)masque);
    }
    return err;
}

uint8_t reglages_maj_heure(void)
{
    return s_maj_heure;
}

esp_err_t reglages_definir_maj_heure(uint8_t heure)
{
    if (heure >= 24) {
        return ESP_ERR_INVALID_ARG;
    }
    if (heure == s_maj_heure) {
        return ESP_OK;
    }
    esp_err_t err = enregistrer(NVS_CLE_MAJ_HEURE, heure);
    if (err == ESP_OK) {
        s_maj_heure = heure;
        ESP_LOGW(TAG, "heure de verification : %u h", (unsigned)heure);
    }
    return err;
}
