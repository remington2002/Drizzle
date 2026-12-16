#include "appairage_noeud.h"

#include <string.h>

#include "bouton.h"
#include "cJSON.h"
#include "esp_http_client.h"
#include "led.h"
#include "decouverte.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mqtt_noeud.h"
#include "prov.h"

static const char *TAG = "appairage";

/* Reponse du maitre, remplie par le handler HTTP. */
static char s_corps[256];
static size_t s_taille = 0;

static esp_err_t http_evenement(esp_http_client_event_t *ev) {
    if (ev->event_id == HTTP_EVENT_ON_DATA && ev->data_len > 0) {
        size_t place = sizeof(s_corps) - 1 - s_taille;
        size_t n = (size_t)ev->data_len < place ? (size_t)ev->data_len : place;
        memcpy(s_corps + s_taille, ev->data, n);
        s_taille += n;
        s_corps[s_taille] = '\0';
    }
    return ESP_OK;
}

/* Appelle le maitre et enregistre les identifiants recus.
 * Retourne vrai si le pot est apparie a la fin de l'appel. */
static bool tenter_appairage(const char *hote, const char *nom) {
    char url[96];
    int l = snprintf(url, sizeof(url), "http://%s/appairage", hote);
    if (l <= 0 || l >= (int)sizeof(url)) {
        return false;
    }

    char demande[96];
    int d = snprintf(demande, sizeof(demande), "{\"pot\":\"%s\"}", nom);
    if (d <= 0 || d >= (int)sizeof(demande)) {
        return false;
    }

    s_taille = 0;
    s_corps[0] = '\0';

    esp_http_client_config_t cfg = {
            .url = url,
            .method = HTTP_METHOD_POST,
            .timeout_ms = 8000,
            .event_handler = http_evenement,
    };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (c == NULL) {
        return false;
    }
    esp_http_client_set_header(c, "Content-Type", "application/json");
    esp_http_client_set_post_field(c, demande, d);

    esp_err_t err = esp_http_client_perform(c);
    int statut = esp_http_client_get_status_code(c);
    esp_http_client_cleanup(c);

    if (err != ESP_OK) {
        ESP_LOGW(TAG, "maitre injoignable : %s", esp_err_to_name(err));
        return false;
    }
    if (statut == 403) {
        /* Fenetre fermee : l'utilisateur doit appuyer sur le bouton du MAITRE
           d'abord. On le dit clairement, sinon il croit que le pot est casse. */
        ESP_LOGW(TAG, "refuse : appuyez d'abord 3 s sur le bouton du maitre");
        return false;
    }
    if (statut != 200) {
        ESP_LOGW(TAG, "reponse inattendue du maitre : %d", statut);
        return false;
    }

    cJSON *r = cJSON_Parse(s_corps);
    if (r == NULL) {
        ESP_LOGW(TAG, "reponse illisible");
        return false;
    }
    cJSON *mdp = cJSON_GetObjectItem(r, "mdp");
    bool ok = false;
    if (cJSON_IsString(mdp) && mdp->valuestring != NULL) {
        ok = (mqtt_noeud_definir_mot_de_passe(mdp->valuestring) == ESP_OK);
        if (ok) {
            ESP_LOGW(TAG, "apparie : identifiants enregistres");
        } else {
            ESP_LOGE(TAG, "echec d'enregistrement en NVS");
        }
    } else {
        ESP_LOGW(TAG, "reponse sans mot de passe");
    }
    cJSON_Delete(r);
    return ok;
}

/* Apres un appairage reussi, le client MQTT doit relire le mot de passe.
   On redemarre : c'est le seul moyen sur de reprendre la config du client
   sans laisser une connexion a moitie etablie. Un redemarrage de pot coute
   une seconde et ne perd rien (l'arrosage local repart de l'etat NVS). */
static void tache_appairage(void *arg) {
    (void)arg;

    char nom[PROV_NOM_TAILLE];
    if (prov_nom_boitier(nom, sizeof(nom)) != ESP_OK) {
        ESP_LOGE(TAG, "nom de boitier indisponible");
        vTaskDelete(NULL);
        return;
    }

    for (;;) {
        if (!bouton_attendre_long(APPAIRAGE_APPUI_MS, 0)) {
            continue;
        }

        ESP_LOGW(TAG, "appui long : demande d'appairage au maitre");
        /* Bleu clignotant pendant la tentative : sans ca, l'appui long ne
           produit rien de visible avant plusieurs secondes. */
        led_etat(LED_APPAIRAGE);

        /* L'adresse du maitre n'est pas connue d'avance : on la demande au
           reseau, comme au demarrage. */
        char hote[16] = {0};
        if (decouverte_maitre(hote, sizeof hote) != ESP_OK) {
            ESP_LOGW(TAG, "aucun maitre sur le reseau : appairage impossible");
            led_etat_bref(LED_APPAIRAGE_ECHEC, LED_RESEAU_PERDU);
            continue;
        }

        /* Le maitre peut etre a plusieurs adresses : on reessaie tant que la
           fenetre reste ouverte. Une seule tentative laisserait l'utilisateur
           devant un geste apparemment sans effet. */
        if (tenter_appairage(hote, nom)) {
            /* La confirmation doit etre VUE : 300 ms de vert clignotant avant
               un redemarrage ne se lisent pas. */
            led_etat_bref(LED_APPAIRAGE_OK, LED_RESEAU_OK);
            vTaskDelay(pdMS_TO_TICKS(3500));
            esp_restart();
        } else {
            led_etat_bref(LED_APPAIRAGE_ECHEC, LED_RESEAU_PERDU);
        }
    }
}

esp_err_t appairage_noeud_demarrer(void) {
    if (bouton_init() != ESP_OK) {
        return ESP_FAIL;
    }
    BaseType_t ok = xTaskCreate(tache_appairage, "appairage", 4096, NULL, 2, NULL);
    return ok == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}
