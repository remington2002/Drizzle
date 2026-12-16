#include <string.h>
#include <stdio.h>
#include <stdbool.h>
#include "esp_log.h"
#include "esp_err.h"
#include "esp_timer.h"
#include "mqtt_client.h"
#include "nvs_flash.h"
#include "prov.h"
#include "mqtt_noeud.h"

#include "led.h"

/* Publication des mesures vers le maitre.

   Volontairement minimal : nous ne sommes pas une passerelle, juste un capteur
   qui dit ce qu'il mesure. Aucun abonnement, aucun etat a tenir. */

static const char *TAG = "mqtt_noeud";

static esp_mqtt_client_handle_t s_client = NULL;
static bool s_connecte = false;
static char s_topic[64];
static int64_t s_derniere_pub_ms = 0;

static void sur_evenement(void *arg, esp_event_base_t base, int32_t id, void *donnees) {
    (void)arg;
    (void)base;
    (void)donnees;

    switch ((esp_mqtt_event_id_t)id) {
    case MQTT_EVENT_CONNECTED:
        s_connecte = true;
        /* Vert fixe : le noeud peut joindre le maitre. C'est TOUTE la
           signification du vert cote client. */
        led_etat(LED_RESEAU_OK);
        ESP_LOGI(TAG, "connecte au maitre, topic '%s'", s_topic);
        break;
    case MQTT_EVENT_DISCONNECTED:
        /* Sans maitre, le pot continue sur ses seuils locaux. On ne bloque
           rien : la reconnexion est automatique. */
        s_connecte = false;
        led_etat(LED_RESEAU_PERDU);
        ESP_LOGW(TAG, "deconnecte du maitre");
        break;
    case MQTT_EVENT_ERROR:
        s_connecte = false;
        led_etat(LED_RESEAU_PERDU);
        ESP_LOGW(TAG, "erreur MQTT, reconnexion automatique");
        break;
    default:
        break;
    }
}

esp_err_t mqtt_noeud_demarrer(const char *hote) {
    if (hote == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    /* Le topic porte le nom du boitier : c'est ce qui permet au maitre de
       distinguer les pots sans configuration supplementaire. */
    char nom[PROV_NOM_TAILLE];
    esp_err_t err = prov_nom_boitier(nom, sizeof(nom));
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nom du boitier indisponible : %s", esp_err_to_name(err));
        return err;
    }
    /* Le nom contient des majuscules et un tiret : valide en MQTT. */
    snprintf(s_topic, sizeof(s_topic), "drizzle/pot/%s/mesure", nom);

    esp_mqtt_client_config_t cfg = {
            .broker.address.hostname = hote,
            .broker.address.transport = MQTT_TRANSPORT_OVER_TCP,
            .broker.address.port = MQTT_PORT_DEFAUT,
            .credentials.username = MQTT_UTILISATEUR,
            /* Mot de passe recu du maitre a l'appairage, lu dans la NVS du pot.
               NULL tant que le pot n'est pas appaire : dans ce cas on ne publie
               pas (le broker refuserait), mais la mesure et l'arrosage local
               continuent. On ne compile JAMAIS ce secret. */
            .credentials.authentication.password = mqtt_noeud_mot_de_passe(),
            .session.keepalive = 60,
            /* 5 s : assez court pour qu'un maitre redemarre se retrouve vite, assez
               long pour ne pas marteler le reseau. */
            .network.reconnect_timeout_ms = 5000,
    };

    s_client = esp_mqtt_client_init(&cfg);
    if (s_client == NULL) {
        return ESP_ERR_NO_MEM;
    }
    esp_mqtt_client_register_event(s_client, ESP_EVENT_ANY_ID, sur_evenement, NULL);
    err = esp_mqtt_client_start(s_client);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "publication vers %s:%d", hote, MQTT_PORT_DEFAUT);
    }
    return err;
}

void mqtt_noeud_publier(int humidite, int brut, int humidite_lissee, int brut_lisse,
                        bool arrosage) {
    if (!s_connecte || s_client == NULL) {
        return;
    }

    /* Plafond de debit : meme si l'appelant s'emballe, on ne depasse pas une
       publication par seconde. C'est cette garantie qui protege la memoire du
       maitre, plus sure que la discipline de l'appelant. */
    int64_t maintenant = esp_timer_get_time() / 1000;
    if (maintenant - s_derniere_pub_ms < MQTT_INTERVALLE_MINI_MS) {
        return;
    }
    s_derniere_pub_ms = maintenant;

    char charge[128];
    int n = snprintf(charge, sizeof(charge),
                     "{\"humidite\":%d,\"brut\":%d,\"humidite_lissee\":%d,"
                     "\"brut_lisse\":%d,\"arrosage\":%s}",
                     humidite, brut, humidite_lissee, brut_lisse, arrosage ? "true" : "false");
    if (n <= 0 || n >= (int)sizeof(charge)) {
        return;
    }

    /* QoS 0 : jamais mis en file par le broker. Une mesure perdue n'a aucune
       importance, la suivante arrive dans 2 secondes. */
    esp_mqtt_client_publish(s_client, s_topic, charge, n, 0, 0);
}

bool mqtt_noeud_connecte(void) {
    return s_connecte;
}

/* Le mot de passe n'est pas compile dans le binaire : il est ecrit en NVS par
   le maitre lors de l'appairage. Un `strings` sur le .bin publie ne doit rien
   reveler d'exploitable. */
#define NVS_ESPACE_MQTT "drizzle_mqtt"
#define CLE_MDP         "mdp"
#define MDP_MAX         65 /* 64 utiles + zero final */

static char s_mdp[MDP_MAX];
static bool s_mdp_lu = false;

const char *mqtt_noeud_mot_de_passe(void) {
    if (s_mdp_lu && s_mdp[0] != '\0') {
        return s_mdp;
    }
    nvs_handle_t h;
    if (nvs_open(NVS_ESPACE_MQTT, NVS_READONLY, &h) != ESP_OK) {
        s_mdp_lu = true;
        return NULL;
    }
    size_t longueur = sizeof(s_mdp);
    esp_err_t err = nvs_get_str(h, CLE_MDP, s_mdp, &longueur);
    nvs_close(h);
    s_mdp_lu = true;
    if (err != ESP_OK || s_mdp[0] == '\0') {
        /* Pot non appaire : il mesurera et arrosera sur ses seuils locaux,
           mais ne publiera pas. */
        ESP_LOGW(TAG, "aucun mot de passe MQTT : pot non appaire");
        return NULL;
    }
    /* Jamais la valeur dans le journal, seulement sa longueur. */
    ESP_LOGI(TAG, "mot de passe MQTT charge (%u car.)", (unsigned)strlen(s_mdp));
    return s_mdp;
}

esp_err_t mqtt_noeud_definir_mot_de_passe(const char *mdp) {
    if (mdp == NULL || mdp[0] == '\0' || strlen(mdp) >= MDP_MAX) {
        return ESP_ERR_INVALID_ARG;
    }
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_ESPACE_MQTT, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_str(h, CLE_MDP, mdp);
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    if (err == ESP_OK) {
        snprintf(s_mdp, sizeof(s_mdp), "%s", mdp);
        s_mdp_lu = true;
    }
    return err;
}
