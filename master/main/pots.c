#include "pots.h"

#include <stdio.h>
#include <string.h>

#include "cJSON.h"
#include "esp_log.h"
#include "nvs.h"

static const char *TAG = "pots";

/* Un espace de noms a part : effacer la configuration des pots ne doit pas
   toucher les secrets, et inversement. */
#define NVS_ESPACE "drizzle_pots"
#define CLE_LISTE  "liste"

/* Meme limite que l'interface : au-dela, on refuse d'enregistrer plutot que
   d'ecraser silencieusement un pot. */
#define MAX_POTS 8
#define NOM_MAX  40

typedef struct {
    char nom[NOM_MAX];
    char etiquette[NOM_MAX];
    pot_config_t cfg;
} entree_t;

static entree_t s_pots[MAX_POTS];
static int s_nb = 0;

/* Serialise toute la liste : la NVS ne permet pas d'enumerer les cles, il
   faut donc garder la liste elle-meme sous une cle unique. */
static esp_err_t sauver_tout(void) {
    cJSON *liste = cJSON_CreateArray();
    if (liste == NULL) {
        return ESP_ERR_NO_MEM;
    }
    for (int i = 0; i < s_nb; i++) {
        cJSON *o = cJSON_CreateObject();
        if (o == NULL) {
            cJSON_Delete(liste);
            return ESP_ERR_NO_MEM;
        }
        /* Cles courtes : le blob doit rester petit, il est reecrit a chaque
           changement d'espece. */
        cJSON_AddStringToObject(o, "n", s_pots[i].nom);
        cJSON_AddStringToObject(o, "l", s_pots[i].etiquette);
        cJSON_AddNumberToObject(o, "e", s_pots[i].cfg.espece_id);
        cJSON_AddNumberToObject(o, "a", s_pots[i].cfg.seuil_arrosage);
        cJSON_AddNumberToObject(o, "b", s_pots[i].cfg.seuil_arret);
        cJSON_AddNumberToObject(o, "i", s_pots[i].cfg.intervalle_reveil_s);
        cJSON_AddItemToArray(liste, o);
    }

    char *texte = cJSON_PrintUnformatted(liste);
    cJSON_Delete(liste);
    if (texte == NULL) {
        return ESP_ERR_NO_MEM;
    }

    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_ESPACE, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        cJSON_free(texte);
        return err;
    }
    err = nvs_set_str(h, CLE_LISTE, texte);
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    cJSON_free(texte);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "enregistrement : %s", esp_err_to_name(err));
    }
    return err;
}

esp_err_t pots_demarrer(void) {
    s_nb = 0;

    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_ESPACE, NVS_READONLY, &h);
    if (err != ESP_OK) {
        /* Aucun pot configure : cas normal d'un boitier neuf. */
        ESP_LOGI(TAG, "aucun pot enregistre");
        return ESP_OK;
    }

    size_t taille = 0;
    err = nvs_get_str(h, CLE_LISTE, NULL, &taille);
    if (err != ESP_OK || taille < 3) {
        nvs_close(h);
        return ESP_OK;
    }

    char *texte = malloc(taille);
    if (texte == NULL) {
        nvs_close(h);
        return ESP_ERR_NO_MEM;
    }
    err = nvs_get_str(h, CLE_LISTE, texte, &taille);
    nvs_close(h);
    if (err != ESP_OK) {
        free(texte);
        return err;
    }

    cJSON *liste = cJSON_Parse(texte);
    free(texte);
    if (liste == NULL) {
        ESP_LOGE(TAG, "liste illisible : les pots devront etre reconfigures");
        return ESP_ERR_INVALID_STATE;
    }

    int n = cJSON_GetArraySize(liste);
    for (int i = 0; i < n && s_nb < MAX_POTS; i++) {
        cJSON *o = cJSON_GetArrayItem(liste, i);
        cJSON *nom = cJSON_GetObjectItem(o, "n");
        if (!cJSON_IsString(nom) || nom->valuestring == NULL) {
            continue;
        }
        entree_t *e = &s_pots[s_nb];
        memset(e, 0, sizeof(*e));
        strncpy(e->nom, nom->valuestring, sizeof(e->nom) - 1);
        cJSON *et = cJSON_GetObjectItem(o, "l");
        if (cJSON_IsString(et) && et->valuestring != NULL) {
            strncpy(e->etiquette, et->valuestring, sizeof(e->etiquette) - 1);
        }
        e->cfg.espece_id = (uint8_t)cJSON_GetNumberValue(cJSON_GetObjectItem(o, "e"));
        e->cfg.seuil_arrosage = (uint16_t)cJSON_GetNumberValue(cJSON_GetObjectItem(o, "a"));
        e->cfg.seuil_arret = (uint16_t)cJSON_GetNumberValue(cJSON_GetObjectItem(o, "b"));
        e->cfg.intervalle_reveil_s = (uint16_t)cJSON_GetNumberValue(cJSON_GetObjectItem(o, "i"));

        if (config_valider(&e->cfg) != ESP_OK) {
            /* Une entree incoherente ne doit pas etre chargee : elle ferait
               arroser n'importe comment. On la saute, l'utilisateur
               reconfigurera ce pot. */
            ESP_LOGW(TAG, "pot '%s' : configuration invalide, ignoree", e->nom);
            continue;
        }
        s_nb++;
    }
    cJSON_Delete(liste);

    ESP_LOGI(TAG, "%d pot(s) configure(s) charge(s)", s_nb);
    return ESP_OK;
}

esp_err_t pots_enregistrer(const char *nom, const pot_config_t *cfg, const char *etiquette) {
    if (nom == NULL || cfg == NULL || nom[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t err = config_valider(cfg);
    if (err != ESP_OK) {
        return err;
    }

    int i = 0;
    for (; i < s_nb; i++) {
        if (strcmp(s_pots[i].nom, nom) == 0) {
            break;
        }
    }
    if (i == s_nb) {
        if (s_nb >= MAX_POTS) {
            ESP_LOGW(TAG, "limite de %d pots atteinte", MAX_POTS);
            return ESP_ERR_NO_MEM;
        }
        memset(&s_pots[i], 0, sizeof(s_pots[i]));
        strncpy(s_pots[i].nom, nom, sizeof(s_pots[i].nom) - 1);
        s_nb++;
    }
    s_pots[i].cfg = *cfg;
    if (etiquette != NULL) {
        memset(s_pots[i].etiquette, 0, sizeof(s_pots[i].etiquette));
        strncpy(s_pots[i].etiquette, etiquette, sizeof(s_pots[i].etiquette) - 1);
    }

    return sauver_tout();
}

bool pots_etiquette(const char *nom, char *out, size_t taille) {
    if (nom == NULL || out == NULL || taille == 0) {
        return false;
    }
    for (int i = 0; i < s_nb; i++) {
        if (strcmp(s_pots[i].nom, nom) == 0 && s_pots[i].etiquette[0] != '\0') {
            snprintf(out, taille, "%s", s_pots[i].etiquette);
            return true;
        }
    }
    return false;
}

bool pots_lire(const char *nom, pot_config_t *out) {
    if (nom == NULL || out == NULL) {
        return false;
    }
    for (int i = 0; i < s_nb; i++) {
        if (strcmp(s_pots[i].nom, nom) == 0) {
            *out = s_pots[i].cfg;
            return true;
        }
    }
    return false;
}

int pots_nombre(void) {
    return s_nb;
}

const char *pots_nom(int i) {
    return (i >= 0 && i < s_nb) ? s_pots[i].nom : NULL;
}

const pot_config_t *pots_config(int i) {
    return (i >= 0 && i < s_nb) ? &s_pots[i].cfg : NULL;
}
