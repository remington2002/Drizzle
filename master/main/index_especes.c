#include "index_especes.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "index";

/* Meme depot que le reste : le catalogue est public, il n'y a rien a cacher. */
#define BASE "https://raw.githubusercontent.com/remington2002/Drizzle/main/catalogue"

/* Un morceau de 64 Ko est deja enorme : a 10 000 especes le plus gros fait
   15 Ko. Au-dela, c'est une erreur de decoupage, pas un catalogue. */
#define TAILLE_MAX_SHARD (64 * 1024)
#define TAILLE_MAX_FICHE (8 * 1024)

static SemaphoreHandle_t s_verrou;
static char *s_cache; /* texte du dernier morceau telecharge */
static size_t s_cache_taille;
static char s_cache_lettre = '\0';
static char *telecharger(const char *url, size_t taille_max, size_t *taille_lue);

static bool s_hors_ligne = false;
static uint32_t s_info_version;
static uint16_t s_info_total;
static int64_t s_info_ms = -1; /* -1 = jamais lu */

void index_invalider(void) {
    if (s_verrou == NULL) {
        return;
    }
    if (xSemaphoreTake(s_verrou, pdMS_TO_TICKS(5000)) != pdTRUE) {
        return;
    }
    free(s_cache);
    s_cache = NULL;
    s_cache_taille = 0;
    s_cache_lettre = '\0';
    s_info_ms = -1;
    s_info_version = 0;
    s_info_total = 0;
    xSemaphoreGive(s_verrou);
}

bool index_info(uint32_t *version, uint16_t *total) {
    if (s_verrou == NULL) {
        return false;
    }
    if (xSemaphoreTake(s_verrou, pdMS_TO_TICKS(15000)) != pdTRUE) {
        return false;
    }

    /* Une heure de cache : le catalogue bouge a l'echelle du mois, pas de la
       minute. Sans cache, chaque affichage de la page ferait une requete TLS
       pour deux nombres. */
    int64_t maintenant = esp_timer_get_time() / 1000;
    bool frais = (s_info_ms >= 0) && (maintenant - s_info_ms < 3600 * 1000);
    if (!frais) {
        size_t taille = 0;
        char *texte = telecharger(BASE "/info.json", 1024, &taille);
        if (texte != NULL) {
            cJSON *racine = cJSON_ParseWithLength(texte, taille);
            free(texte);
            if (racine != NULL) {
                cJSON *v = cJSON_GetObjectItem(racine, "version");
                cJSON *t = cJSON_GetObjectItem(racine, "total");
                if (cJSON_IsNumber(v) && cJSON_IsNumber(t)) {
                    s_info_version = (uint32_t)v->valueint;
                    s_info_total = (uint16_t)t->valueint;
                    s_info_ms = maintenant;
                }
                cJSON_Delete(racine);
            }
        }
    }

    bool connu = (s_info_ms >= 0);
    if (version != NULL) {
        *version = s_info_version;
    }
    if (total != NULL) {
        *total = s_info_total;
    }
    xSemaphoreGive(s_verrou);
    return connu;
}

void index_secours(uint16_t *seuil_arrosage, uint16_t *seuil_arret, char *libelle,
                   size_t taille_libelle) {
    /* Le seul profil qui existe sans reseau. Ce n'est pas une espece du
       catalogue : c'est le dos de la main, pour qu'un pot neuf reste
       configurable quand la box est en panne. 25/45 = le profil « modere »
       generique, celui qui ne noie pas et ne laisse pas secher. */
    if (seuil_arrosage != NULL) {
        *seuil_arrosage = 25;
    }
    if (seuil_arret != NULL) {
        *seuil_arret = 45;
    }
    if (libelle != NULL && taille_libelle > 0) {
        snprintf(libelle, taille_libelle, "%s", "Plante verte (générique)");
    }
}

esp_err_t index_fiche_brute(uint16_t id, char *dest, size_t taille) {
    if (dest == NULL || taille == 0 || s_verrou == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (xSemaphoreTake(s_verrou, pdMS_TO_TICKS(15000)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }

    char url[160];
    snprintf(url, sizeof url, BASE "/especes/%u.json", (unsigned)id);

    /* Une fiche tronquee serait un JSON invalide : mieux vaut refuser que
       servir un objet casse que l'interface afficherait vide. */
    size_t max = (taille - 1 < TAILLE_MAX_FICHE) ? taille - 1 : TAILLE_MAX_FICHE;
    size_t lue = 0;
    char *texte = telecharger(url, max, &lue);
    if (texte == NULL) {
        xSemaphoreGive(s_verrou);
        return s_hors_ligne ? ESP_FAIL : ESP_ERR_NOT_FOUND;
    }
    if (lue >= max) {
        free(texte);
        xSemaphoreGive(s_verrou);
        return ESP_ERR_INVALID_SIZE;
    }
    memcpy(dest, texte, lue);
    dest[lue] = '\0';
    free(texte);
    xSemaphoreGive(s_verrou);
    return ESP_OK;
}

esp_err_t index_demarrer(void) {
    if (s_verrou == NULL) {
        s_verrou = xSemaphoreCreateMutex();
        if (s_verrou == NULL) {
            return ESP_ERR_NO_MEM;
        }
    }
    free(s_cache);
    s_cache = NULL;
    s_cache_taille = 0;
    s_cache_lettre = '\0';
    return ESP_OK;
}

bool index_hors_ligne(void) {
    return s_hors_ligne;
}

/* ---------------------------------------------------------------- */
/* Telechargement                                                    */
/* ---------------------------------------------------------------- */

typedef struct {
    char *donnees;
    size_t taille;
    size_t capacite;
    bool trop_grand;
} tampon_t;

static esp_err_t sur_morceau(esp_http_client_event_t *evt) {
    tampon_t *t = evt->user_data;
    if (evt->event_id != HTTP_EVENT_ON_DATA || t == NULL) {
        return ESP_OK;
    }
    if (t->taille + (size_t)evt->data_len > t->capacite) {
        t->trop_grand = true;
        return ESP_FAIL;
    }
    memcpy(t->donnees + t->taille, evt->data, (size_t)evt->data_len);
    t->taille += (size_t)evt->data_len;
    return ESP_OK;
}

/* Telecharge dans un tampon alloue. Rend NULL en cas d'echec, sans distinguer
   les causes : l'appelant n'a qu'une chose a faire de cette information. */
static char *telecharger(const char *url, size_t taille_max, size_t *taille_lue) {
    tampon_t t = {
            .donnees = malloc(taille_max + 1),
            .taille = 0,
            .capacite = taille_max,
            .trop_grand = false,
    };
    if (t.donnees == NULL) {
        return NULL;
    }

    esp_http_client_config_t cfg = {
            .url = url,
            .event_handler = sur_morceau,
            .user_data = &t,
            .timeout_ms = 8000,
            /* Le certificat est verifie : sans ca, n'importe qui pourrait servir
               une fiche d'espece avec des seuils fantaisistes, et le boitier
               noierait la plante en toute confiance. */
            .crt_bundle_attach = esp_crt_bundle_attach,
    };

    esp_http_client_handle_t cli = esp_http_client_init(&cfg);
    if (cli == NULL) {
        free(t.donnees);
        return NULL;
    }
    esp_http_client_set_header(cli, "User-Agent", "drizzle-master");

    esp_err_t err = esp_http_client_perform(cli);
    int statut = esp_http_client_get_status_code(cli);
    esp_http_client_cleanup(cli);

    if (err != ESP_OK || t.trop_grand || statut != 200 || t.taille == 0) {
        /* 404 = ce morceau n'existe pas (aucune espece sous cette lettre).
           Ce n'est pas une panne : afficher « hors ligne » ferait croire a un
           probleme de reseau alors qu'il n'y a simplement rien a trouver. */
        if (statut == 404) {
            s_hors_ligne = false;
            ESP_LOGI(TAG, "%s : aucune entree", url);
        } else {
            s_hors_ligne = true;
            ESP_LOGW(TAG, "%s : %s (statut %d, %u o)", url,
                     t.trop_grand ? "trop grand" : esp_err_to_name(err), statut,
                     (unsigned)t.taille);
        }
        free(t.donnees);
        return NULL;
    }

    s_hors_ligne = false;
    t.donnees[t.taille] = '\0'; /* la capacite reserve cet octet */
    *taille_lue = t.taille;
    return t.donnees;
}

/* ---------------------------------------------------------------- */
/* Recherche                                                         */
/* ---------------------------------------------------------------- */

/* Lettre de decoupage : la meme regle que tools/decouper_catalogue.py, sinon
   on demanderait un morceau qui n'existe pas. */
static char lettre_de(const char *texte) {
    for (const char *p = texte; *p; p++) {
        unsigned char c = (unsigned char)*p;
        if (c >= 'A' && c <= 'Z') {
            c = (unsigned char)(c - 'A' + 'a');
        }
        if (c >= 'a' && c <= 'z') {
            return (char)c;
        }
    }
    return '_';
}

/* Sous-chaine sans tenir compte de la casse. Les accents ne sont pas replies :
   « rose » ne trouvera pas « rosé ». Le generateur ecrit les deux formes dans
   l'index quand c'est necessaire, et une recherche ratee n'a jamais fait
   mourir une plante. */
static bool contient(const char *texte, const char *motif) {
    if (motif[0] == '\0') {
        return true;
    }
    size_t n = strlen(motif);
    for (const char *p = texte; *p; p++) {
        size_t i = 0;
        while (i < n && p[i] && tolower((unsigned char)p[i]) == tolower((unsigned char)motif[i])) {
            i++;
        }
        if (i == n) {
            return true;
        }
    }
    return false;
}

/* Charge le morceau de la lettre demandee. Verrou deja tenu par l'appelant. */
static bool charger_morceau(char lettre) {
    if (s_cache != NULL && s_cache_lettre == lettre) {
        return true;
    }
    free(s_cache);
    s_cache = NULL;
    s_cache_taille = 0;
    s_cache_lettre = '\0';

    char url[160];
    snprintf(url, sizeof url, BASE "/index/%c.txt", lettre);

    size_t taille = 0;
    char *texte = telecharger(url, TAILLE_MAX_SHARD, &taille);
    if (texte == NULL) {
        return false;
    }
    s_cache = texte;
    s_cache_taille = taille;
    s_cache_lettre = lettre;
    ESP_LOGI(TAG, "morceau '%c' : %u octets", lettre, (unsigned)taille);
    return true;
}

size_t index_chercher(const char *texte, index_resultat_t *dest, size_t max) {
    if (texte == NULL || dest == NULL || max == 0 || s_verrou == NULL) {
        return 0;
    }
    if (xSemaphoreTake(s_verrou, pdMS_TO_TICKS(15000)) != pdTRUE) {
        return 0;
    }

    size_t n = 0;
    if (charger_morceau(lettre_de(texte))) {
        char *ligne = s_cache;
        while (ligne != NULL && *ligne != '\0' && n < max) {
            char *fin = strchr(ligne, '\n');
            if (fin != NULL) {
                *fin = '\0';
            }
            /* Format impose par le generateur : id|cle|libelle */
            char *barre1 = strchr(ligne, '|');
            if (barre1 != NULL) {
                *barre1 = '\0';
                char *cle = barre1 + 1;
                char *barre2 = strchr(cle, '|');
                char *libelle = (barre2 != NULL) ? barre2 + 1 : cle;
                if (barre2 != NULL) {
                    *barre2 = '\0';
                }
                if (contient(cle, texte) || contient(libelle, texte)) {
                    dest[n].id = (uint16_t)atoi(ligne);
                    snprintf(dest[n].nom, sizeof dest[n].nom, "%s", cle);
                    snprintf(dest[n].libelle, sizeof dest[n].libelle, "%s", libelle);
                    n++;
                }
            }
            ligne = (fin != NULL) ? fin + 1 : NULL;
        }
    }
    /* Le texte mis a la corne est celui du cache : on le relit au prochain
       appel. Le detruire ligne par ligne n'est pas un probleme, mais garder un
       index des debuts de lignes couterait de la RAM pour rien. */
    xSemaphoreGive(s_verrou);
    return n;
}

/* ---------------------------------------------------------------- */
/* Fiche                                                             */
/* ---------------------------------------------------------------- */

static void copier_champ(cJSON *racine, const char *cle, char *dest, size_t taille) {
    if (dest == NULL || taille == 0) {
        return;
    }
    cJSON *v = cJSON_GetObjectItem(racine, cle);
    if (cJSON_IsString(v) && v->valuestring != NULL) {
        snprintf(dest, taille, "%s", v->valuestring);
    }
}

esp_err_t index_fiche(uint16_t id, uint16_t *seuil_arrosage, uint16_t *seuil_arret, char *libelle,
                      size_t taille_libelle, char *profil, size_t taille_profil) {
    if (s_verrou == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (xSemaphoreTake(s_verrou, pdMS_TO_TICKS(15000)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }

    char url[160];
    snprintf(url, sizeof url, BASE "/especes/%u.json", (unsigned)id);

    size_t taille = 0;
    char *texte = telecharger(url, TAILLE_MAX_FICHE, &taille);
    if (texte == NULL) {
        xSemaphoreGive(s_verrou);
        /* 404 = espece inexistante, le reste = reseau. On ne les confond pas :
           l'interface doit pouvoir dire « inconnue » et non « hors ligne ». */
        return s_hors_ligne ? ESP_FAIL : ESP_ERR_NOT_FOUND;
    }

    cJSON *racine = cJSON_ParseWithLength(texte, taille);
    free(texte);
    if (racine == NULL) {
        xSemaphoreGive(s_verrou);
        return ESP_ERR_INVALID_RESPONSE;
    }

    cJSON *a = cJSON_GetObjectItem(racine, "seuil_arrosage");
    cJSON *b = cJSON_GetObjectItem(racine, "seuil_arret");
    if (!cJSON_IsNumber(a) || !cJSON_IsNumber(b)) {
        cJSON_Delete(racine);
        xSemaphoreGive(s_verrou);
        return ESP_ERR_INVALID_RESPONSE;
    }

    /* Le profil arrive en texte ("rare", "modere", "soif") : c'est la forme
       stable du catalogue, celle qui survit a un reordonnancement des enums. */
    *seuil_arrosage = (uint16_t)a->valueint;
    *seuil_arret = (uint16_t)b->valueint;
    copier_champ(racine, "libelle", libelle, taille_libelle);
    copier_champ(racine, "profil", profil, taille_profil);

    cJSON_Delete(racine);
    xSemaphoreGive(s_verrou);
    return ESP_OK;
}
