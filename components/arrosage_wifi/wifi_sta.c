#include "wifi_sta.h"

#include "led.h"

#include <string.h>
#include "esp_log.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "prov.h"

static const char *TAG = "wifi_sta";

#define BIT_CONNECTE    BIT0
#define BIT_ECHEC       BIT1

static EventGroupHandle_t s_bits = NULL;
static esp_netif_t *s_netif = NULL;
static bool s_initialise = false;
static bool s_demarre = false;

static char s_ip[16] = {0};
static char s_ssid[PROV_MAX_SSID + 1] = {0};
static uint8_t s_derniere_erreur = 0;

const char *wifi_sta_ip(void)   { return s_ip; }
const char *wifi_sta_ssid(void) { return s_ssid; }
uint8_t wifi_sta_derniere_erreur(void) { return s_derniere_erreur; }

static void sur_evenement_wifi(void *arg, esp_event_base_t base,
                              int32_t id, void *donnees)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *d = (wifi_event_sta_disconnected_t *)donnees;
        s_derniere_erreur = d->reason;
        /* Rouge fixe : plus de reseau local. C'est l'information la plus utile
           du boitier -- « il n'est plus joignable ». */
        led_etat(LED_RESEAU_PERDU);
        /* Pas de reconnexion automatique : on laisse l'appelant decider.
           Un noeud sur batterie ne doit pas tourner en boucle a essayer. */
        xEventGroupSetBits(s_bits, BIT_ECHEC);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        led_etat(LED_RESEAU_OK);
        ip_event_got_ip_t *e = (ip_event_got_ip_t *)donnees;
        snprintf(s_ip, sizeof(s_ip), IPSTR, IP2STR(&e->ip_info.ip));
        xEventGroupSetBits(s_bits, BIT_CONNECTE);
    }
}

static bool etat_connu_du_driver(void)
{
    return s_initialise && s_demarre;
}

wifi_sta_resultat_t wifi_sta_connecter(void)
{
    /* Identifiants : rien a tenter si le boitier n'a jamais ete configure. */
    char pass[PROV_MAX_PASS + 1];
    esp_err_t err = prov_lire_wifi(s_ssid, sizeof(s_ssid), pass, sizeof(pass));
    if (err != ESP_OK) {
        s_ssid[0] = '\0';
        return WIFI_STA_PAS_DE_CONFIG;
    }

    if (s_bits == NULL) {
        s_bits = xEventGroupCreate();
        if (s_bits == NULL) {
            return WIFI_STA_TIMEOUT;
        }
    }
    xEventGroupClearBits(s_bits, BIT_CONNECTE | BIT_ECHEC);
    s_derniere_erreur = 0;
    s_ip[0] = '\0';

    if (!s_initialise) {
        err = esp_netif_init();
        /* ESP_ERR_INVALID_STATE : deja initialise par un autre composant. */
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
            ESP_LOGE(TAG, "esp_netif_init : %s", esp_err_to_name(err));
            return WIFI_STA_TIMEOUT;
        }

        err = esp_event_loop_create_default();
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
            ESP_LOGE(TAG, "boucle d'evenements : %s", esp_err_to_name(err));
            return WIFI_STA_TIMEOUT;
        }

        s_netif = esp_netif_create_default_wifi_sta();

        /* Meme nom que le SSID du point d'acces : l'utilisateur voit
           "Arrosage-Pot-XXXX" dans la liste des Wi-Fi ET sur son reseau,
           sans avoir a comprendre que ce sont deux choses differentes.
           Le nom doit etre fixe AVANT le demarrage du Wi-Fi, sinon il n'est
           pas transmis au serveur DHCP. */
        char nom[PROV_NOM_TAILLE];
        if (prov_nom_boitier(nom, sizeof(nom)) == ESP_OK) {
            esp_err_t herr = esp_netif_set_hostname(s_netif, nom);
            if (herr != ESP_OK) {
                ESP_LOGW(TAG, "nom reseau non applique : %s",
                         esp_err_to_name(herr));
            } else {
                ESP_LOGI(TAG, "nom sur le reseau : %s", nom);
            }
        }

        wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
        err = esp_wifi_init(&init);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "esp_wifi_init : %s", esp_err_to_name(err));
            return WIFI_STA_TIMEOUT;
        }

        ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                                   sur_evenement_wifi, NULL));
        ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                                   sur_evenement_wifi, NULL));
        s_initialise = true;
    }

    wifi_config_t cfg = {0};
    strncpy((char *)cfg.sta.ssid, s_ssid, sizeof(cfg.sta.ssid) - 1);
    strncpy((char *)cfg.sta.password, pass, sizeof(cfg.sta.password) - 1);
    /* Accepter un reseau ouvert autant qu'un WPA2 : sinon un mot de passe vide
       fait echouer la connexion sans raison visible. */
    if (pass[0] == '\0') {
        cfg.sta.threshold.authmode = WIFI_AUTH_OPEN;
    } else {
        cfg.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
    }
    memset(pass, 0, sizeof(pass));   /* le mot de passe ne traine pas en pile */

    err = esp_wifi_set_mode(WIFI_MODE_STA);
    if (err == ESP_OK) err = esp_wifi_set_config(WIFI_IF_STA, &cfg);
    if (err == ESP_OK && !s_demarre) err = esp_wifi_start();
    if (err == ESP_OK && s_demarre) {
        /* Deja demarre : set_config ne relance pas la connexion. */
        err = esp_wifi_connect();
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "demarrage station : %s", esp_err_to_name(err));
        return WIFI_STA_TIMEOUT;
    }
    s_demarre = true;

    ESP_LOGI(TAG, "connexion a '%s'...", s_ssid);

    EventBits_t bits = xEventGroupWaitBits(s_bits, BIT_CONNECTE | BIT_ECHEC,
                                          pdFALSE, pdFALSE,
                                          pdMS_TO_TICKS(WIFI_STA_TIMEOUT_MS));

    if (bits & BIT_CONNECTE) {
        ESP_LOGI(TAG, "connecte a '%s', IP %s", s_ssid, s_ip);
        return WIFI_STA_CONNECTE;
    }

    if (bits & BIT_ECHEC) {
        /* 15 = 4WAY_HANDSHAKE_TIMEOUT (mot de passe), 201 = NO_AP_FOUND,
           205 = CONNECTION_FAILED. */
        switch (s_derniere_erreur) {
        case WIFI_REASON_NO_AP_FOUND:
            ESP_LOGW(TAG, "reseau '%s' introuvable (code %u)",
                     s_ssid, s_derniere_erreur);
            return WIFI_STA_INTROUVABLE;
        case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
        case WIFI_REASON_HANDSHAKE_TIMEOUT:
        case WIFI_REASON_AUTH_FAIL:
            ESP_LOGW(TAG, "mot de passe refuse pour '%s' (code %u)",
                     s_ssid, s_derniere_erreur);
            return WIFI_STA_MOT_DE_PASSE;
        default:
            ESP_LOGW(TAG, "echec de connexion a '%s' (code %u)",
                     s_ssid, s_derniere_erreur);
            return WIFI_STA_TIMEOUT;
        }
    }

    ESP_LOGW(TAG, "pas de reponse en %d s", WIFI_STA_TIMEOUT_MS / 1000);
    return WIFI_STA_TIMEOUT;
}

void wifi_sta_arreter(void)
{
    if (s_demarre) {
        esp_wifi_disconnect();
        esp_wifi_stop();
        s_demarre = false;
    }
    if (s_initialise) {
        esp_wifi_deinit();
        if (s_netif != NULL) {
            esp_netif_destroy_default_wifi(s_netif);
            s_netif = NULL;
        }
        s_initialise = false;
    }
    if (s_bits != NULL) {
        vEventGroupDelete(s_bits);
        s_bits = NULL;
    }
    s_ip[0] = '\0';
}
