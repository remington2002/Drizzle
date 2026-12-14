#include "config.h"

#include <string.h>
#include <stdio.h>
#include "cJSON.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "esp_log.h"

static const char *TAG = "config";
static const char *NVS_NAMESPACE = "arrosage";
static const char *NVS_KEY_POT = "pot";

void config_defaut(pot_config_t *out)
{
    if (out == NULL) {
        return;
    }
    out->seuil_arrosage = 30;
    out->seuil_arret = 45;
    out->intervalle_reveil_s = CONFIG_INTERVALLE_DEFAUT_S;
    out->espece_id = 0;
}

esp_err_t config_valider(const pot_config_t *c)
{
    if (c == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    /* Les deux seuils doivent etre dans 0..100 */
    if (c->seuil_arrosage > 100 || c->seuil_arret > 100) {
        return ESP_ERR_INVALID_ARG;
    }
    /* Arroser doit se declencher AVANT l'arret, sinon il n'y a pas d'hysteresis */
    if (c->seuil_arrosage >= c->seuil_arret) {
        return ESP_ERR_INVALID_ARG;
    }
    /* L'intervalle doit rester dans les bornes projet */
    if (c->intervalle_reveil_s < CONFIG_INTERVALLE_MIN_S ||
        c->intervalle_reveil_s > CONFIG_INTERVALLE_MAX_S) {
        return ESP_ERR_INVALID_ARG;
    }
    return ESP_OK;
}

esp_err_t config_load_pot(pot_config_t *out)
{
    if (out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READONLY, &h);
    if (err != ESP_OK) {
        config_defaut(out);
        return err;
    }

    size_t taille = sizeof(pot_config_t);
    err = nvs_get_blob(h, NVS_KEY_POT, out, &taille);
    nvs_close(h);

    if (err != ESP_OK || taille != sizeof(pot_config_t)) {
        config_defaut(out);
        return (err == ESP_OK) ? ESP_ERR_INVALID_SIZE : err;
    }

    /* Une config corrompue en NVS ne doit pas empecher le demarrage */
    if (config_valider(out) != ESP_OK) {
        ESP_LOGW(TAG, "config NVS invalide, retour au defaut");
        config_defaut(out);
        return ESP_ERR_INVALID_STATE;
    }
    return ESP_OK;
}

esp_err_t config_save_pot(const pot_config_t *in)
{
    esp_err_t err = config_valider(in);
    if (err != ESP_OK) {
        return err;
    }

    nvs_handle_t h;
    err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }

    err = nvs_set_blob(h, NVS_KEY_POT, in, sizeof(pot_config_t));
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err;
}

esp_err_t config_export_json(const pot_config_t *in, char *buf, size_t buf_len)
{
    if (in == NULL || buf == NULL || buf_len == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    cJSON *root = cJSON_CreateObject();
    if (root == NULL) {
        return ESP_ERR_NO_MEM;
    }

    cJSON_AddNumberToObject(root, "v", CONFIG_SCHEMA_VERSION);
    cJSON_AddNumberToObject(root, "seuil_arrosage", in->seuil_arrosage);
    cJSON_AddNumberToObject(root, "seuil_arret", in->seuil_arret);
    cJSON_AddNumberToObject(root, "intervalle_s", in->intervalle_reveil_s);
    cJSON_AddNumberToObject(root, "espece", in->espece_id);

    char *txt = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (txt == NULL) {
        return ESP_ERR_NO_MEM;
    }

    size_t len = strlen(txt);
    esp_err_t err = ESP_OK;
    if (len + 1 > buf_len) {
        err = ESP_ERR_INVALID_SIZE;
    } else {
        memcpy(buf, txt, len + 1);
    }
    cJSON_free(txt);
    return err;
}

esp_err_t config_import_json(const char *json, size_t len, pot_config_t *out)
{
    if (json == NULL || out == NULL || len == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    cJSON *root = cJSON_ParseWithLength(json, len);
    if (root == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t err = ESP_OK;
    pot_config_t c;

    cJSON *v = cJSON_GetObjectItemCaseSensitive(root, "v");
    if (!cJSON_IsNumber(v)) {
        err = ESP_ERR_INVALID_ARG;
        goto fin;
    }
    if (v->valueint != CONFIG_SCHEMA_VERSION) {
        /* Schema inconnu : on ne devine pas les champs, on refuse */
        err = ESP_ERR_NOT_SUPPORTED;
        goto fin;
    }

    cJSON *sa = cJSON_GetObjectItemCaseSensitive(root, "seuil_arrosage");
    cJSON *sr = cJSON_GetObjectItemCaseSensitive(root, "seuil_arret");
    cJSON *iv = cJSON_GetObjectItemCaseSensitive(root, "intervalle_s");
    cJSON *es = cJSON_GetObjectItemCaseSensitive(root, "espece");

    if (!cJSON_IsNumber(sa) || !cJSON_IsNumber(sr) ||
        !cJSON_IsNumber(iv) || !cJSON_IsNumber(es)) {
        err = ESP_ERR_INVALID_ARG;
        goto fin;
    }

    c.seuil_arrosage = (uint16_t)sa->valueint;
    c.seuil_arret = (uint16_t)sr->valueint;
    c.intervalle_reveil_s = (uint16_t)iv->valueint;
    c.espece_id = (uint16_t)es->valueint;

    err = config_valider(&c);
    if (err == ESP_OK) {
        *out = c;
    }

fin:
    cJSON_Delete(root);
    return err;
}
