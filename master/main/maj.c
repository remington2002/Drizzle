#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include "esp_log.h"
#include "esp_err.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "version.h"
#include "maj.h"
#include "reglages.h"
#include "journal.h"

static const char *TAG = "maj";

/* Taille maximale de la reponse GitHub qu'on accepte de garder.
   La reponse complete d'une release pese 10 a 30 Ko d'apres les mesures
   faites sur api.github.com : 8 Ko suffisent pour le tag et le nom des
   fichiers, et bornent la memoire qu'un serveur distant peut nous faire
   consommer. */
#define REPONSE_MAX  8192

static char s_reponse[REPONSE_MAX];
static int  s_reponse_len = 0;
static char s_version_dispo[24] = {0};

/* Heure de la derniere interrogation reussie, en ms depuis le demarrage.
   0 = jamais interroge. L'interface s'en sert pour dire « verifie il y a
   12 min » plutot qu'un « a jour » qui ne prouve rien. */
static volatile int64_t s_derniere_verif_ms = 0;
/* Demande de verification immediate, posee par l'interface. */
static volatile bool s_forcer = false;

/* ---------------------------------------------------------------- */
/* Interrogation de GitHub                                           */
/* ---------------------------------------------------------------- */

static esp_err_t sur_donnees(esp_http_client_event_t *ev)
{
    if (ev->event_id == HTTP_EVENT_ON_DATA) {
        int place = REPONSE_MAX - s_reponse_len - 1;
        if (ev->data_len > place) {
            /* Tronque plutot que de deborder. Le tag est toujours au debut du
               JSON, donc tronquer ne nous prive pas de l'information utile. */
            ev->data_len = place;
        }
        if (ev->data_len > 0) {
            memcpy(s_reponse + s_reponse_len, ev->data, (size_t)ev->data_len);
            s_reponse_len += ev->data_len;
            s_reponse[s_reponse_len] = '\0';
        }
    }
    return ESP_OK;
}

/* Cherche "tag_name":"v1.2.3" dans la reponse JSON.
   Evite d'embarquer cJSON dans le maitre pour une seule valeur. */
static bool extraire_tag(const char *json, char *dest, size_t taille)
{
    const char *cle = "\"tag_name\"";
    const char *p = strstr(json, cle);
    if (p == NULL) {
        return false;
    }
    p = strchr(p, ':');
    if (p == NULL) {
        return false;
    }
    p = strchr(p, '"');
    if (p == NULL) {
        return false;
    }
    p++;
    const char *fin = strchr(p, '"');
    if (fin == NULL || fin == p) {
        return false;
    }
    size_t n = (size_t)(fin - p);
    if (n >= taille) {
        n = taille - 1;
    }
    memcpy(dest, p, n);
    dest[n] = '\0';
    return true;
}

static bool verifier_une_fois(const char *depot)
{
    char url[128];
    snprintf(url, sizeof(url), "https://api.github.com/repos/%s/releases/latest", depot);

    s_reponse_len = 0;
    s_reponse[0] = '\0';

    esp_http_client_config_t cfg = {
        .url = url,
        .event_handler = sur_donnees,
        .timeout_ms = 10000,
        /* Le certificat est verifie : sans ca, un faux GitHub pourrait annoncer
           une version bidon. On ne telecharge pas encore au nom de cette
           information, mais laisser une porte ouverte pour un numero de version
           n'apporte rien. Le bundle evite d'embarquer un fichier de racines a
           la main. */
        .crt_bundle_attach = esp_crt_bundle_attach,
    };

    esp_http_client_handle_t cli = esp_http_client_init(&cfg);
    if (cli == NULL) {
        return false;
    }
    esp_http_client_set_header(cli, "User-Agent", "drizzle-master");

    esp_err_t err = esp_http_client_perform(cli);
    int statut = esp_http_client_get_status_code(cli);
    esp_http_client_cleanup(cli);

    if (err != ESP_OK) {
        ESP_LOGW(TAG, "GitHub injoignable : %s", esp_err_to_name(err));
        return false;
    }
    /* GitHub a repondu : la verification a bien eu lieu, meme si la reponse
       est un 404 (aucune release publiee). Sans cette ligne, l'interface
       affichait « jamais verifie » alors que le boitier venait d'interroger
       GitHub -- un mensonge qui fait croire a une tache morte. */
    s_derniere_verif_ms = esp_timer_get_time() / 1000;
    if (statut != 200) {
        /* 404 = aucune release publiee. Ce n'est pas une panne. */
        ESP_LOGI(TAG, "GitHub repond %d (aucune release ?)", statut);
        return false;
    }

    char tag[24];
    if (!extraire_tag(s_reponse, tag, sizeof(tag))) {
        ESP_LOGW(TAG, "reponse sans tag_name");
        return false;
    }

    maj_comparaison_t c = maj_comparer(ARROSAGE_VERSION, tag);
    ESP_LOGI(TAG, "locale %s, GitHub %s", ARROSAGE_VERSION, tag);

    if (c == MAJ_PLUS_RECENTE) {
        snprintf(s_version_dispo, sizeof(s_version_dispo), "%s", tag);
        ESP_LOGI(TAG, "mise a jour disponible : %s", tag);
        journal_noter("version %s disponible (installee : %s)", tag, ARROSAGE_VERSION);
    } else if (c == MAJ_PLUS_ANCIENNE) {
        ESP_LOGW(TAG, "GitHub publie une version plus ancienne (%s) : ignoree", tag);
    } else {
        s_version_dispo[0] = '\0';
        ESP_LOGI(TAG, "a jour");
    }
    return true;
}

static void tache_maj(void *arg)
{
    const char *depot = arg;
    /* L'echeance est absolue : une verification forcee ne decale pas la
       prochaine verification periodique. */
    int64_t prochaine = 0;
    while (true) {
        int64_t maintenant = esp_timer_get_time() / 1000;

        bool forcer = s_forcer;
        if (forcer) {
            s_forcer = false;
        }
        /* Desactivee, la tache ne fait rien du tout : aucune requete, aucun
           reveil reseau. Elle reboucle une fois par seconde, ce qui ne coute
           rien a un boitier alimente sur secteur. */
        if (forcer || (reglages_maj_auto() && maintenant >= prochaine)) {
            verifier_une_fois(depot);
            prochaine = esp_timer_get_time() / 1000 + MAJ_INTERVALLE_MS;
        }
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

esp_err_t maj_demarrer(const char *depot)
{
    if (depot == NULL || depot[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }
    /* 8 Ko de pile : une requete TLS plus l'analyse de la reponse. */
    BaseType_t ok = xTaskCreate(tache_maj, "maj", 8192, (void *)depot, 2, NULL);
    return (ok == pdPASS) ? ESP_OK : ESP_ERR_NO_MEM;
}

const char *maj_version_disponible(void)
{
    return s_version_dispo[0] ? s_version_dispo : NULL;
}

int64_t maj_derniere_verification_s(void)
{
    if (s_derniere_verif_ms == 0) {
        return -1;   /* jamais verifie */
    }
    return (esp_timer_get_time() / 1000 - s_derniere_verif_ms) / 1000;
}

void maj_verifier_maintenant(void)
{
    s_forcer = true;
}
