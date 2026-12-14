#include <stdio.h>
#include "esp_log.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "prov.h"
#include "bouton.h"
#include "horloge.h"
#include "catalogue.h"
#include "secrets.h"
#include "appairage.h"
#include "led.h"
#include "pots.h"
#include "esp_system.h"
#include "wifi_sta.h"
#include "version.h"
#include "master.h"

#include "decouverte.h"
#include "reglages.h"
#include "journal.h"
#include "maj.h"

/* Maitre Drizzle : broker MQTT, interface web, future decision d'arrosage.
   Aucun ecran, aucune application : tout se fait depuis un navigateur. */

static const char *TAG = "master";

/* Le mot de passe MQTT n'est PAS un #define : un secret compile se lit avec
   `strings` sur le .bin publie. Il est genere au premier demarrage et garde en
   NVS (cf. secrets.h). */
/* Depôt GitHub ou sont publiees les versions. Vide tant qu'aucune release
   n'existe : la detection tourne alors a vide sans erreur bloquante. */
#define MAJ_DEPOT  "remington2002/Drizzle"

esp_err_t mqtt_demarrer_local(void);

/* Tache de supervision : redemarre le maître proprement si le Wi-Fi tombe.

   Sans elle, le maître reste joignable sur le reseau local mais un changement
   de box le laisse muet jusqu'au prochain debranchement. La reconnexion est
   ici et non dans wifi_sta, qui reste volontairement sans etat. */
static void tache_supervision(void *arg)
{
    (void)arg;
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(30000));
        /* s_ip est un tableau, jamais NULL : une IP perdue laisse une chaine
           vide. C'est le seul temoin fiable sans ajouter d'etat dans wifi_sta. */
        const char *ip = wifi_sta_ip();
        if (ip == NULL || ip[0] == '\0') {
            ESP_LOGW(TAG, "Wi-Fi perdu, tentative de reconnexion");
            journal_noter("Wi-Fi perdu");
            if (wifi_sta_connecter() == WIFI_STA_CONNECTE) {
                ESP_LOGI(TAG, "reconnecte, IP %s", wifi_sta_ip());
                journal_noter("Wi-Fi retrouve (%s)", wifi_sta_ip());
            }
        }
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "Drizzle maitre %s", arrosage_version_string());

    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        /* NVS d'une version precedente : on l'efface plutot que de refuser de
           demarrer. Un maitre qui ne boote pas est plus grave qu'une config
           perdue. */
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);

    /* Journal avant tout le reste : si la suite echoue, on veut au moins
       savoir que le boitier a tente de demarrer. */
    journal_demarrer();
    journal_noter("demarrage %s", arrosage_version_string());

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    /* Secrets AVANT tout : le portail de configuration comme le broker en ont
       besoin, et un boitier neuf doit creer son mot de passe MQTT avant de
       partir en mode configuration. */
    secrets_demarrer();

    /* LED d'etat : elle ne sert a rien avant, mais elle ne coute rien et elle
       est le seul temoin visible du boitier. Elle s'allume sur les evenements
       (fenetre d'appairage, succes, refus). */
    if (led_demarrer() != ESP_OK) {
        ESP_LOGW(TAG, "LED d'etat indisponible, le reste fonctionne");
    } else {
        /* Blanc tant que le reseau n'est pas etabli : on ne sait pas encore
           si la carte a des identifiants, si elle associe, ou si elle va
           ouvrir son point d'acces. */
        /* Rouge fixe tant qu'on n'a pas d'IP : c'est exact, le boitier n'est
           pas joignable a cet instant. Il passe au bleu si aucun Wi-Fi n'est
           enregistre, au vert des que le reseau repond. */
        led_etat(LED_RESEAU_PERDU);
    }

    /* Bouton : plus d'appui long au demarrage (il effacait le Wi-Fi sans
       confirmation, alors que reconfigurer par le portail fait la meme chose
       sans rien detruire). Le bouton ne sert plus qu'a ouvrir le portail. */
    esp_err_t berr = bouton_init();
    if (berr != ESP_OK) {
        ESP_LOGW(TAG, "bouton indisponible (%s), demarrage normal",
                 esp_err_to_name(berr));
    }

    /* Premier demarrage ou Wi-Fi efface : point d'acces de configuration.
       L'utilisateur se connecte depuis son telephone, saisit le Wi-Fi de la
       maison, le boitier redemarre tout seul.

       CAS 28 DE LA SPEC : aucun SSID n'est emis avant un geste sur le bouton.
       Un boitier neuf ne diffuse donc rien -- rien a scanner, rien a attaquer
       par le reseau. */
    prov_etat_t etat;
    prov_etat(&etat);

    /* Double appui en fonctionnement normal : le drapeau force la reouverture
       du portail au demarrage suivant, meme si le Wi-Fi est configure. */
    bool force = prov_portail_force();
    if (force) {
        ESP_LOGW(TAG, "portail force : ouverture demandee par le bouton");
        prov_forcage_consomme();   /* une seule fois, pas a chaque boot */
        etat.provisionne = false;  /* on passe par le chemin du portail */
    }

    if (!etat.provisionne) {
        /* Le drapeau force veut dire que l'utilisateur VIENT d'appuyer : on
           n'attend pas un second geste. Sinon (boitier neuf), on attend. */
        if (!force) {
            ESP_LOGW(TAG, "aucun Wi-Fi enregistre : appuyez DEUX FOIS sur BOOT");
            if (!bouton_attendre_double(0)) {
                /* Sans bouton utilisable, on ne peut pas rester muet pour
                   toujours : un boitier injoignable est un retour SAV. */
                ESP_LOGW(TAG, "bouton inutilisable : portail ouvert d'office");
            }
        }
        esp_err_t perr = prov_demarrer(NULL);
        if (perr != ESP_OK) {
            ESP_LOGE(TAG, "prov_demarrer : %s", esp_err_to_name(perr));
        }
        while (true) {
            vTaskDelay(pdMS_TO_TICKS(10000));
        }
    }
    ESP_LOGI(TAG, "Wi-Fi enregistre : '%s'", etat.ssid);

    wifi_sta_resultat_t wifi = wifi_sta_connecter();
    if (wifi == WIFI_STA_CONNECTE) {
        ESP_LOGI(TAG, "reseau joignable, IP %s", wifi_sta_ip());
        /* Apres le Wi-Fi, jamais avant : NTP sans reseau ne sert a rien. */
        horloge_demarrer();
        /* Le catalogue se charge en tache : le demarrage n'attend pas GitHub,
           et le repli flash fonctionne deja hors ligne. */
        catalogue_demarrer();
        /* Combien coute le catalogue ? On le mesure au lieu de le supposer :
           l'empreinte flash est visible dans le binaire, l'empreinte RAM ne
           l'est pas, et c'est elle qui compte sur une puce a 512 Ko. */
        ESP_LOGI(TAG, "RAM libre apres catalogue : %u o (minimum atteint : %u o)",
                 (unsigned)esp_get_free_heap_size(),
                 (unsigned)esp_get_minimum_free_heap_size());
    } else {
        /* Le maître peut tourner sans Wi-Fi : le broker et l'UI fonctionnent
           en local, et la supervision retentera. Il perd en revanche la
           possibilite d'etre joint depuis un telephone. */
        ESP_LOGW(TAG, "pas de reseau au demarrage (code %d) : interface locale seulement", wifi);
    }

    ESP_ERROR_CHECK(broker_demarrer());

    /* Les pots n'ont aucune adresse a connaitre : ils demandent qui est le
       maitre sur le reseau local et lisent l'adresse de l'expediteur. */
    if (decouverte_servir() != ESP_OK) {
        ESP_LOGW(TAG, "decouverte indisponible : les pots devront etre fleches a la main");
    }

    /* Le client local se connecte au broker du meme boitier. Il faut le lancer
       apres le broker, sinon la premiere connexion echoue et on attend le
       delai de reconnexion. */
    vTaskDelay(pdMS_TO_TICKS(500));
    err = mqtt_demarrer_local();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "client MQTT local : %s", esp_err_to_name(err));
    } else {
        /* Apres le client MQTT : l'appairage publie sur ce meme client. */
        appairage_demarrer();
    }

    /* Avant l'interface : elle precharge les pots deja configures. */
    pots_demarrer();
    ESP_ERROR_CHECK(http_demarrer());

    /* Reglages avant la detection de mise a jour : la tache a besoin de savoir
       si l'utilisateur a demande qu'on ne verifie pas. */
    reglages_demarrer();

    /* Detection de mise a jour. Depôt vide : la tache se contente de reessayer
       sans rien casser. A renseigner quand une release existe. */
    err = maj_demarrer(MAJ_DEPOT);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "detection de mise a jour indisponible : %s", esp_err_to_name(err));
    }

    xTaskCreate(tache_supervision, "supervision", 3072, NULL, 3, NULL);

    /* Surveillance du bouton : un double appui ouvre le portail. L'attente se
       fait en tache de fond, la tache consomme la demande dans la boucle
       ci-dessous -- on ne change jamais de mode Wi-Fi depuis une autre tache,
       la coupure arriverait au milieu d'une requete HTTP en cours. */
    if (bouton_surveiller() != ESP_OK) {
        ESP_LOGW(TAG, "surveillance du bouton indisponible");
    }

    ESP_LOGI(TAG, "pret : interface sur http://%s/", wifi_sta_ip() ? wifi_sta_ip() : "<ip>");

    /* Boucle principale : traitement des demandes venues d'ailleurs. */
    for (;;) {
        if (prov_portail_est_demande()) {
            prov_portail_consommer_demande();
            if (prov_portail_possible()) {
                ESP_LOGW(TAG, "ouverture du portail de configuration");
                /* On pose le drapeau AVANT de redemarrer : sans lui, le
                   boitier repartirait en mode normal (Wi-Fi toujours valide)
                   et le double appui n'aurait aucun effet visible. */
                if (prov_forcer_portail() != ESP_OK) {
                    ESP_LOGE(TAG, "impossible de persister la demande de portail");
                }
                esp_restart();
            } else {
                ESP_LOGW(TAG, "portail refuse : operation en cours");
            }
        }
        vTaskDelay(pdMS_TO_TICKS(200));
    }
}
