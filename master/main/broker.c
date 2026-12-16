#include <string.h>
#include "esp_log.h"
#include "secrets.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mosq_broker.h"
#include "master.h"

/* Broker MQTT embarque : c'est lui qui recoit les mesures des pots et qui
   diffuse les commandes. Sans lui, chaque pot devrait joindre chaque autre
   pot, ce qui ne tient pas des qu'il y en a trois.

   Le broker vit dans sa propre tache et ne rend jamais la main :
   mosq_broker_run() est bloquant par conception. */

static const char *TAG = "broker";

static TaskHandle_t s_tache = NULL;

/* Les identifiants viennent de master.h : ils sont communs a tous les
   boitiers, comme le code de la page de configuration. Ils empechent un voisin
   de publier de fausses mesures ou de commander une pompe, sans transformer
   l'installation en exercice d'administration systeme. Ils sont visibles dans
   le binaire : ce n'est pas une defense contre un attaquant determine, c'est
   une defense contre le voisin. */

static int verifier_client(const char *client_id, const char *username, const char *password,
                           int password_len) {
    (void)client_id;

    /* PAS de connexion anonyme.
     *
     * Le broker embarque ne sait pas restreindre les topics par client (le
     * port mosquitto n'expose aucun ACL). Autoriser un anonyme « juste pour
     * demander son mot de passe » lui permettrait aussi de PUBLIER de fausses
     * mesures ou de s'abonner a tout : on ne peut pas le limiter.
     *
     * L'appairage passe donc par HTTP, pas par MQTT : un endpoint dedie sur le
     * port 80, qui ne fait qu'une chose et qui n'est ouvert que pendant la
     * fenetre d'appairage (cf. http_appairage.c). */
    if (username == NULL || password == NULL) {
        ESP_LOGW(TAG, "connexion refusee : identifiants absents");
        return 1;
    }
    if (strcmp(username, MQTT_UTILISATEUR) != 0) {
        ESP_LOGW(TAG, "connexion refusee : utilisateur inconnu '%s'", username);
        return 1;
    }
    const char *attendu = secrets_mqtt_passe();
    if (attendu == NULL) {
        /* Sans secret charge, on refuse tout plutot que d'accepter n'importe
           qui : un broker ouvert est pire qu'un broker muet. */
        ESP_LOGE(TAG, "connexion refusee : aucun secret MQTT charge");
        return 1;
    }
    size_t n = strlen(attendu);
    /* Comparaison a temps constant : s'arreter au premier octet different
       laisserait deviner le mot de passe par le temps de reponse. */
    unsigned char diff = (unsigned char)((size_t)password_len != n);
    size_t min = ((size_t)password_len < n) ? (size_t)password_len : n;
    for (size_t i = 0; i < min; i++) {
        diff |= (unsigned char)(password[i] ^ attendu[i]);
    }
    if (diff != 0) {
        ESP_LOGW(TAG, "connexion refusee : mot de passe incorrect");
        return 1;
    }
    ESP_LOGI(TAG, "client accepte : '%s'", client_id ? client_id : "?");
    return 0;
}

static void tache_broker(void *arg) {
    (void)arg;

    struct mosq_broker_config config = {
            .host = "0.0.0.0",
            .port = MQTT_PORT,
            .tls_cfg = NULL,
            .handle_connect_cb = verifier_client,
    };

    ESP_LOGI(TAG, "broker MQTT sur le port %d", MQTT_PORT);
    mosq_broker_run(&config); /* ne rend jamais la main */

    /* Si on arrive ici, le broker s'est arrete : ce n'est pas normal. */
    ESP_LOGE(TAG, "le broker s'est arrete de facon inattendue");
    s_tache = NULL;
    vTaskDelete(NULL);
}

esp_err_t broker_demarrer(void) {
    if (s_tache != NULL) {
        return ESP_OK;
    }

    /* 8 Ko de pile : le broker en demande 5 au minimum, on garde une marge
       pour les quelques clients simultanes d'un usage domestique. */
    BaseType_t ok = xTaskCreate(tache_broker, "broker", 8192, NULL, 5, &s_tache);
    return (ok == pdPASS) ? ESP_OK : ESP_ERR_NO_MEM;
}
