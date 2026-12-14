#include <stdio.h>
#include "esp_log.h"
#include "appairage_noeud.h"
#include "led.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "driver/gpio.h"
#include "prov.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "wifi_sta.h"
#include "sensor.h"
#include "mqtt_noeud.h"
#include "decouverte.h"
#include "version.h"

static const char *TAG = "node";

/* Vrai si le maitre a repondu a la sonde au demarrage. Sert a distinguer deux
   pannes : « le maitre a change d'adresse » (il faut oublier et rechercher) et
   « le maitre est eteint » (il n'y a rien a corriger, on attend). */
static bool s_adresse_verifiee = false;

/* Cablage valide sur la AYWHP XD050 (docs/cablage-valide.md) :
 *   Noir  (G) -> GND
 *   Rouge (V) -> 3V3   (alimentation permanente pour l'instant)
 *   Jaune (S) -> GPIO0 (ADC1_CH0)
 * L'alimentation pilotee par GPIO reviendra en Task 6 pour la consommation. */
#define SENSOR_ADC_GPIO    0
/* Alimentation pilotee : la sonde resistive tire 35 mA et chauffe si elle reste
   alimentee, ce qui fait deriver la mesure. On ne l'allume que pendant la
   lecture. Mettre -1 si le fil rouge est sur 3V3. */
#define SENSOR_POWER_GPIO  5

/* Calibration : PROVISOIRE, un seul point fiable.
 *
 * Mesures reelles (sonde alimentee par GPIO5, 2026-12-14) :
 *   a l'air libre       : 0      (les pointes ne conduisent pas du tout)
 *   pot recemment arrose: 2510   (stable 2505-2512)
 *   dans l'eau          : 2511
 *
 * Aucune echelle constructeur ne correspond : la fiche Elecfreaks (0-950) est
 * contredite par ces mesures. C'est une sonde de CONDUCTIVITE, pas d'humidite
 * proportionnelle : hors de tout milieu conducteur elle tombe a zero.
 *
 * Le point sec manque. Tant qu'il n'est pas mesure (laisser le pot secher
 * plusieurs jours sans arroser, puis relever), le pourcentage n'indique qu'une
 * tendance et ne doit pas servir a declencher un arrosage. */
#define CAL_SEC     0
#define CAL_HUMIDE  2510

/* Surveille la liaison avec le maitre.
 *
 * Un pot muet n'affiche qu'une LED rouge : l'utilisateur ne peut rien en
 * faire. Si le maitre ne repond plus alors qu'il repondait au demarrage, c'est
 * presque toujours que son bail DHCP a change. On oublie l'adresse et on
 * redemarre une fois : le pot repart en diffusion et le retrouve seul.
 *
 * Un seul redemarrage, et seulement si une adresse avait ete verifiee : un
 * maitre simplement eteint ne doit pas faire redemarrer les pots en boucle,
 * ce serait de la consommation pour rien.
 */
static void tache_lien(void *arg)
{
    (void)arg;
    int echecs = 0;
    int tours_sans_adresse = 0;

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(15000));
        if (mqtt_noeud_connecte()) {
            echecs = 0;
            tours_sans_adresse = 0;
            continue;
        }

        /* Aucune adresse trouvee au demarrage : le maitre n'etait pas la.
           Ce cas est banal -- une coupure de courant rallume les deux
           boitiers dans un ordre quelconque. Sans cette nouvelle recherche,
           le pot restait muet jusqu'a sa propre coupure suivante, alors que
           le maitre etait revenu depuis longtemps. Une tentative toutes les
           5 min : chercher plus souvent ne ferait que reveiller la radio. */
        if (!s_adresse_verifiee) {
            if (++tours_sans_adresse < 20) {
                continue;
            }
            tours_sans_adresse = 0;
            char hote[16] = {0};
            if (decouverte_maitre(hote, sizeof hote) == ESP_OK) {
                ESP_LOGW(TAG, "maitre apparu depuis le demarrage : %s", hote);
                s_adresse_verifiee = true;
                echecs = 0;
                esp_err_t merr = mqtt_noeud_demarrer(hote);
                if (merr != ESP_OK) {
                    ESP_LOGW(TAG, "MQTT indisponible : %s", esp_err_to_name(merr));
                }
            } else {
                ESP_LOGW(TAG, "toujours aucun maitre : nouvelle tentative dans 5 min");
            }
            continue;
        }

        if (++echecs < 4) {
            continue;   /* 60 s de silence avant de conclure */
        }
        ESP_LOGW(TAG, "maitre muet depuis 60 s : adresse oubliee, redemarrage");
        decouverte_oublier();
        vTaskDelay(pdMS_TO_TICKS(300));
        esp_restart();
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "arrosage %s", arrosage_version_string());

    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);

    /* LED d'etat : la seule chose que l'utilisateur voit du noeud. Rouge fixe
       tant qu'il ne joint pas le maitre ; bleu respirant si le point d'acces
       s'ouvre ; vert fixe des que le broker repond. */
    if (led_demarrer() != ESP_OK) {
        ESP_LOGW(TAG, "LED d'etat indisponible, le reste fonctionne");
    } else {
        led_etat(LED_RESEAU_PERDU);
    }

    /* Premier demarrage ou Wi-Fi efface : on ouvre le point d'acces.
       L'utilisateur se connecte depuis son telephone, saisit le Wi-Fi de la
       maison, le boitier redemarre tout seul. */
    prov_etat_t etat;
    prov_etat(&etat);
    if (!etat.provisionne) {
        ESP_LOGI(TAG, "aucun Wi-Fi enregistre -> mode configuration");
        ESP_ERROR_CHECK(esp_netif_init());
        ESP_ERROR_CHECK(esp_event_loop_create_default());
        esp_err_t perr = prov_demarrer(NULL);
        if (perr != ESP_OK) {
            ESP_LOGE(TAG, "prov_demarrer : %s", esp_err_to_name(perr));
        }
        /* L'AP tourne jusqu'a ce que l'utilisateur valide : la page redemarre
           la carte, donc on ne rend jamais la main ici. */
        while (true) {
            vTaskDelay(pdMS_TO_TICKS(10000));
        }
    }
    ESP_LOGI(TAG, "Wi-Fi enregistre : '%s'", etat.ssid);

    /* Connexion au Wi-Fi de la maison. Bloquant le temps d'obtenir une IP.
       En cas d'echec on continue quand meme : le noeud mesure et arrose sur
       ses seuils locaux, puis retentera au prochain cycle. Un pot qui ne se
       connecte pas ne doit pas cesser d'arroser. */
    wifi_sta_resultat_t wifi = wifi_sta_connecter();
    switch (wifi) {
    case WIFI_STA_CONNECTE:
        ESP_LOGI(TAG, "reseau joignable, IP %s", wifi_sta_ip());
        break;
    case WIFI_STA_PAS_DE_CONFIG:
        ESP_LOGW(TAG, "aucun Wi-Fi : fonctionnement en autonome");
        break;
    case WIFI_STA_MOT_DE_PASSE:
        ESP_LOGE(TAG, "mot de passe Wi-Fi refuse : reconfigurer le pot");
        break;
    case WIFI_STA_INTROUVABLE:
        ESP_LOGW(TAG, "Wi-Fi '%s' introuvable : hors de portee ?",
                 wifi_sta_ssid());
        break;
    case WIFI_STA_TIMEOUT:
    default:
        ESP_LOGW(TAG, "Wi-Fi injoignable : fonctionnement en autonome");
        break;
    }

    /* Adresse du maitre : demandee au reseau, jamais ecrite ici. Le bail DHCP
       d'une box n'est pas garanti stable ; un pot muet parce que le maitre a
       change d'adresse serait incomprehensible pour l'utilisateur. */
    if (wifi == WIFI_STA_CONNECTE) {
        char hote[16] = {0};
        esp_err_t derr = decouverte_maitre(hote, sizeof hote);
        s_adresse_verifiee = (derr == ESP_OK);
        if (derr == ESP_OK) {
            esp_err_t merr = mqtt_noeud_demarrer(hote);
            if (merr != ESP_OK) {
                ESP_LOGW(TAG, "MQTT indisponible : %s", esp_err_to_name(merr));
            }
        } else {
            ESP_LOGW(TAG, "aucun maitre trouve : le pot mesure et arrose seul");
        }
        /* Appairage : le pot attend un appui long sur son bouton, puis demande
           ses identifiants au maitre. Il n'a pas besoin du Wi-Fi pour cette
           etape, mais il en a besoin pour joindre le maitre. */
        if (appairage_noeud_demarrer() != ESP_OK) {
            ESP_LOGW(TAG, "surveillance d'appairage indisponible");
        }
    }

    sensor_config_t cfg = {
        .adc_gpio = SENSOR_ADC_GPIO,
        .power_gpio = SENSOR_POWER_GPIO,
        .inverse = true,           /* Octopus EF04027 : la valeur monte en s'humidifiant */
        .cal_sec = CAL_SEC,
        .cal_humide = CAL_HUMIDE,
    };

    err = sensor_init(&cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "sensor_init : %s", esp_err_to_name(err));
        return;
    }

    xTaskCreate(tache_lien, "lien", 3072, NULL, 1, NULL);

    /* Moyenne glissante sur 15 mesures (30 s) : si le signal a une composante
       lente stable sous le bruit, c'est elle qui nous interesse pour les seuils. */
    #define FENETRE 15
    static uint16_t hist[FENETRE];
    static int n_hist = 0;
    static int i_hist = 0;

    while (true) {
        uint16_t brut = 0;
        err = sensor_lire_brut(&brut);
        if (err == ESP_OK) {
            hist[i_hist] = brut;
            i_hist = (i_hist + 1) % FENETRE;
            if (n_hist < FENETRE) n_hist++;

            uint32_t somme = 0;
            for (int i = 0; i < n_hist; i++) somme += hist[i];
            uint16_t lisse = (uint16_t)(somme / n_hist);

            uint8_t pct = sensor_brut_vers_pct(brut);
            uint8_t pct_lisse = sensor_brut_vers_pct(lisse);
            ESP_LOGI(TAG, "brut=%4u (%3u%%)  moy30s=%4u (%3u%%)", brut, pct, lisse, pct_lisse);

            /* On publie les deux valeurs, et chacune a son usage :
               - l'instantane fait vivre l'affichage (une vraie variation se
                 voit tout de suite) ;
               - la moyenne sur 30 s porte la decision, pour qu'un pic de bruit
                 ne declenche pas une pompe.
               Ne publier que la moyenne transformait chaque changement reel en
               escalier de 15 marches : une remontee de 0 a 98 % s'affichait
               par bonds de 6 points toutes les deux secondes. */
            mqtt_noeud_publier(pct, brut, pct_lisse, lisse, false);
        } else {
            ESP_LOGE(TAG, "mesure impossible : %s", esp_err_to_name(err));
            /* Se taire ferait passer un fil debranche pour un boitier eteint :
               le maitre afficherait « plus de signal » et l'utilisateur
               chercherait le Wi-Fi. On publie donc une mesure a -1, qui veut
               dire « je suis la, ma sonde ne repond pas ». */
            mqtt_noeud_publier(-1, 0, -1, 0, false);
        }
        vTaskDelay(pdMS_TO_TICKS(2000));
    }
}
