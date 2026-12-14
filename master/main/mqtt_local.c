#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "esp_log.h"
#include "secrets.h"
#include "esp_err.h"
#include "mqtt_client.h"
#include "cJSON.h"
#include "master.h"

/* Le maitre s'abonne a son propre broker pour recevoir les mesures des pots.

   C'est la maniere habituelle : router les messages a la main entre clients
   demanderait de reimplementer ce que le broker fait deja, et de tenir un
   etat reseau pour chaque pot. */

static const char *TAG = "mqtt";

/* Payload JSON publie par les pots :
   {"humidite":62,"brut":2504,"arrosage":false} */

static esp_mqtt_client_handle_t s_client = NULL;

/* Recupere le nom du pot depuis le topic : drizzle/pot/<nom>/mesure */
static bool nom_depuis_topic(const char *topic, int len, char *dest, size_t taille)
{
    static const char prefixe[] = "drizzle/pot/";
    size_t n_prefixe = sizeof(prefixe) - 1;

    if ((size_t)len <= n_prefixe || strncmp(topic, prefixe, n_prefixe) != 0) {
        return false;
    }
    const char *debut = topic + n_prefixe;
    const char *fin = memchr(debut, '/', (size_t)len - n_prefixe);
    if (fin == NULL) {
        return false;
    }
    size_t n = (size_t)(fin - debut);
    if (n == 0 || n >= taille) {
        return false;
    }
    memcpy(dest, debut, n);
    dest[n] = '\0';
    return true;
}

static void traiter_mesure(const char *topic, int topic_len,
                           const char *data, int data_len)
{
    char nom[40];
    if (!nom_depuis_topic(topic, topic_len, nom, sizeof(nom))) {
        ESP_LOGW(TAG, "topic inattendu : %.*s", topic_len, topic);
        return;
    }

    /* cJSON exige une chaine terminee : on copie le payload, qui n'est pas
       nul-terminé dans l'evenement MQTT. */
    char corps[256];
    if (data_len <= 0 || data_len >= (int)sizeof(corps)) {
        ESP_LOGW(TAG, "mesure de taille invalide (%d octets)", data_len);
        return;
    }
    memcpy(corps, data, (size_t)data_len);
    corps[data_len] = '\0';

    cJSON *racine = cJSON_Parse(corps);
    if (racine == NULL) {
        ESP_LOGW(TAG, "JSON invalide de '%s' : %s", nom, corps);
        return;
    }

    cJSON *h = cJSON_GetObjectItem(racine, "humidite");
    cJSON *b = cJSON_GetObjectItem(racine, "brut");
    cJSON *hl = cJSON_GetObjectItem(racine, "humidite_lissee");
    cJSON *bl = cJSON_GetObjectItem(racine, "brut_lisse");
    cJSON *a = cJSON_GetObjectItem(racine, "arrosage");

    if (cJSON_IsNumber(h) && cJSON_IsNumber(b)) {
        bool arrosage = cJSON_IsTrue(a);
        etat_maj(nom, h->valueint, b->valueint,
                 cJSON_IsNumber(hl) ? hl->valueint : -1,
                 cJSON_IsNumber(bl) ? bl->valueint : 0, arrosage);
        ESP_LOGI(TAG, "%s : %d %% (moyenne %d %%, brut %d)%s", nom, h->valueint,
                 cJSON_IsNumber(hl) ? hl->valueint : -1, b->valueint,
                 arrosage ? " -- arrose" : "");
    } else {
        ESP_LOGW(TAG, "mesure de '%s' incomplete : %s", nom, corps);
    }
    cJSON_Delete(racine);
}

static void gestion_evenement(void *arg, esp_event_base_t base,
                              int32_t id, void *donnees)
{
    (void)arg; (void)base;
    esp_mqtt_event_handle_t ev = donnees;

    switch ((esp_mqtt_event_id_t)id) {
    case MQTT_EVENT_CONNECTED:
        ESP_LOGI(TAG, "connecte au broker local");
        esp_mqtt_client_subscribe(ev->client, TOPIC_MESURES, 1);
        break;
    case MQTT_EVENT_DISCONNECTED:
        /* Le broker tourne dans le meme boitier : une deconnexion signifie
           qu'il a redemarre. La reconnexion est automatique cote client. */
        ESP_LOGW(TAG, "deconnecte du broker, reconnexion automatique");
        break;
    case MQTT_EVENT_DATA:
        traiter_mesure(ev->topic, ev->topic_len, ev->data, ev->data_len);
        break;
    case MQTT_EVENT_ERROR:
        ESP_LOGE(TAG, "erreur MQTT");
        break;
    default:
        break;
    }
}

esp_err_t mqtt_demarrer_local(void)
{
    esp_mqtt_client_config_t cfg = {
        .broker.address.hostname = "127.0.0.1",
        .broker.address.transport = MQTT_TRANSPORT_OVER_TCP,
        .broker.address.port = MQTT_PORT,
        .credentials.username = MQTT_UTILISATEUR,
        /* Lu a l'execution : le mot de passe est genere au premier demarrage
           et vit en NVS, il n'est jamais compile dans le binaire. */
        .credentials.authentication.password = secrets_mqtt_passe(),
        /* Un pot qui publie pendant que le maitre redemarre ne doit pas
           perdre ses mesures : on garde la session. */
        .session.keepalive = 60,
        .network.reconnect_timeout_ms = 2000,
    };

    s_client = esp_mqtt_client_init(&cfg);
    if (s_client == NULL) {
        return ESP_ERR_NO_MEM;
    }
    esp_mqtt_client_register_event(s_client, ESP_EVENT_ANY_ID, gestion_evenement, NULL);
    return esp_mqtt_client_start(s_client);
}
