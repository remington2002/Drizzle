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
#include "esp_sleep.h"
#include "esp_timer.h"
#include "driver/usb_serial_jtag.h"
#include "wifi_sta.h"
#include "sensor.h"
#include "mqtt_noeud.h"
#include "decouverte.h"
#include "bouton.h"
#include "version.h"
#include "noeud.h"

static const char *TAG = "node";

/* ------------------------------------------------------------------ */
/* Cadence                                                            */
/* ------------------------------------------------------------------ */

/* Reveil toutes les 5 minutes.
 *
 * Le pot publiait toutes les 2 s en restant eveille : la radio ne s'eteignait
 * jamais, soit environ 90 mA en permanence -- quelques heures sur une batterie,
 * et de la chaleur dans un pot. L'humidite d'une terre change en heures, pas en
 * secondes : cinq minutes suffisent pour decider d'un arrosage, et le sommeil
 * profond ramene la consommation a quelques microamperes entre deux reveils.
 */
#define REVEIL_S 300

/* Mesures prises a chaque reveil, espacees de 250 ms.
 *
 * Huit mesures en deux secondes remplacent la moyenne glissante de 15 mesures
 * sur 30 s d'avant : le role est le meme -- ne pas laisser un pic de bruit
 * ouvrir une pompe -- mais il n'y a plus de fenetre glissante a maintenir en
 * memoire entre deux sommeils, puisque la memoire est effacee a chaque reveil.
 */
#define NB_MESURES    8
#define ESPACEMENT_MS 250

/* Attente maximale de la connexion MQTT apres le Wi-Fi. Au-dela, on publie
   quand meme ce qu'on peut et on retourne dormir : un pot qui reste eveille
   parce que le broker traine viderait sa batterie pour rien. */
#define MQTT_ATTENTE_MS 6000

/* Duree d'affichage de la LED a chaque reveil. La LED dit une seule chose --
   « je joins le maitre ou non » -- et elle doit le dire sans rester allumee :
   une WS2812 en veille permanente se voit dans un salon la nuit et coute plus
   cher que tout le reste du cycle.
 */
#define LED_MS 400

/* ------------------------------------------------------------------ */
/* Garde d'arrosage                                                   */
/* ------------------------------------------------------------------ */

/* Fin de la periode pendant laquelle le sommeil est interdit, en ms depuis le
   demarrage. 0 = rien en cours.
 *
 * REGLE DU PROJET : le noeud ne dort JAMAIS pendant qu'une pompe tourne. Un
 * arrosage interrompu par un sommeil ne reprend pas tout seul, et la plante
 * recoit une fraction de ce qui etait decide -- sans que personne ne le sache,
 * puisque du point de vue du maitre la commande a bien ete envoyee.
 *
 * Le module de pompe appellera noeud_garder_eveille(duree_ms) au demarrage de
 * chaque arrosage. Tant que la pompe n'est pas cablee, personne ne l'appelle :
 * la garde est en place, pas contournee.
 */
static volatile int64_t s_eveil_jusqua_ms = 0;

static int64_t maintenant_ms(void) {
    return esp_timer_get_time() / 1000;
}

void noeud_garder_eveille(int duree_ms) {
    int64_t fin = maintenant_ms() + duree_ms;
    if (fin > s_eveil_jusqua_ms) {
        s_eveil_jusqua_ms = fin;
    }
}

/* Attend la fin d'un arrosage en cours avant d'autoriser le sommeil. */
static void attendre_fin_arrosage(void) {
    while (s_eveil_jusqua_ms > maintenant_ms()) {
        vTaskDelay(pdMS_TO_TICKS(200));
    }
}

/* ------------------------------------------------------------------ */
/* Un cycle de reveil                                                 */
/* ------------------------------------------------------------------ */

/* Une mesure complete, telle qu'elle circule ensuite.
 *
 * Avant, mesurer() remplissait quatre pointeurs et chaque appelant devait
 * repasser les arguments dans le bon ordre a mqtt_noeud_publier() : deux
 * endroits a corriger si le format change, et une inversion d'indice qui ne
 * produit aucune erreur de compilation (pct et lisse sont tous deux des int).
 */
typedef struct {
    bool ok;        /* au moins une lecture valide */
    uint16_t brut;  /* derniere lecture, en points ADC */
    int pct;        /* % de la derniere lecture */
    uint16_t lisse; /* moyenne des lectures valides */
    int pct_lisse;  /* % de la moyenne */
} mesure_t;

/* Mesure : la sonde est alimentee le temps de la lecture (sensor_lire_brut
   s'en charge), ce qui evite qu'elle chauffe et fasse deriver la mesure. */
static mesure_t mesurer(void) {
    mesure_t m = {.ok = false, .brut = 0, .pct = -1, .lisse = 0, .pct_lisse = -1};
    uint32_t somme = 0;
    int n = 0;

    for (int i = 0; i < NB_MESURES; i++) {
        uint16_t brut = 0;
        esp_err_t err = sensor_lire_brut(&brut);
        if (err == ESP_OK) {
            somme += brut;
            m.brut = brut;
            n++;
        } else {
            /* La cause exacte, pas seulement « echec » : apres un reveil de
               sommeil profond, un ADC qui refuse et une sonde hors plage se
               ressemblent de l'exterieur et n'ont pas le meme remede. */
            ESP_LOGW(TAG, "lecture %d : %s", i, esp_err_to_name(err));
        }
        if (i + 1 < NB_MESURES) {
            vTaskDelay(pdMS_TO_TICKS(ESPACEMENT_MS));
        }
    }

    if (n == 0) {
        ESP_LOGE(TAG, "mesure impossible");
        return m;
    }

    m.ok = true;
    m.lisse = (uint16_t)(somme / (uint32_t)n);
    m.pct = sensor_brut_vers_pct(m.brut);
    m.pct_lisse = sensor_brut_vers_pct(m.lisse);
    ESP_LOGI(TAG, "brut=%4u (%3d%%)  moy2s=%4d (%3d%%)", m.brut, m.pct, m.lisse, m.pct_lisse);
    return m;
}

/* Publication : un seul endroit sait ce qu'on envoie au maitre.
   Une mesure ratee n'est PAS un silence : on publie -1, qui veut dire « je suis
   la, ma sonde ne repond pas ». Se taire ferait passer un fil debranche pour un
   boitier eteint. */
static void publier(const mesure_t *m) {
    if (m->ok) {
        mqtt_noeud_publier(m->pct, m->brut, m->pct_lisse, m->lisse, false);
    } else {
        mqtt_noeud_publier(-1, 0, -1, 0, false);
    }
}

static void cycle(void) {
    mesure_t m = mesurer();

    /* Etat du reseau : c'est la seule chose que la LED dit. */
    wifi_sta_resultat_t wifi = wifi_sta_connecter();
    led_etat(wifi == WIFI_STA_CONNECTE ? LED_RESEAU_OK : LED_RESEAU_PERDU);

    if (wifi == WIFI_STA_CONNECTE) {
        char hote[16] = {0};
        if (decouverte_maitre(hote, sizeof hote) == ESP_OK) {
            if (mqtt_noeud_demarrer(hote) == ESP_OK) {
                /* Attente bornee : le client se connecte en tache de fond. */
                int64_t limite = maintenant_ms() + MQTT_ATTENTE_MS;
                while (!mqtt_noeud_connecte() && maintenant_ms() < limite) {
                    vTaskDelay(pdMS_TO_TICKS(100));
                }
                publier(&m);
            } else {
                ESP_LOGW(TAG, "MQTT indisponible");
            }
        } else {
            ESP_LOGW(TAG, "aucun maitre trouve");
        }
    } else {
        ESP_LOGW(TAG, "reseau injoignable : rien publie, on redort");
    }

    /* La LED s'eteint explicitement : en sommeil profond la broche n'est plus
       pilotee, et une WS2812 garde sa derniere couleur. */
    vTaskDelay(pdMS_TO_TICKS(LED_MS));
    led_etat(LED_ETEINTE);
}

/* ------------------------------------------------------------------ */
/* Mode banc                                                          */
/* ------------------------------------------------------------------ */

/* Boucle utilisee quand un cable USB est branche : mesure toutes les 2 s et
   publication, sans jamais dormir.
 *
 * Pourquoi ne pas simplement sauter le sommeil et s'arreter : un boitier qui ne
 * mesure plus pendant qu'on le regarde sur la table est indistinguishable d'un
 * boitier en panne. Le banc doit montrer ce que montrera le terrain -- une
 * mesure qui evolue -- avec seulement la cadence de la table.
 *
 * Ici la LED reste ALLUMEE en permanence, contrairement au terrain : le cable
 * fournit le courant, donc l'afficheur ne coute rien, et c'est pendant le
 * developpement qu'on a besoin de lire l'etat du reseau d'un coup d'oeil.
 */
static void boucle_de_banc(void) {
    while (true) {
        mesure_t m = mesurer();
        publier(&m);
        led_etat(mqtt_noeud_connecte() ? LED_RESEAU_OK : LED_RESEAU_PERDU);
        vTaskDelay(pdMS_TO_TICKS(2000));
    }
}

void app_main(void) {
    ESP_LOGI(TAG, "arrosage %s", arrosage_version_string());

    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);

    if (led_demarrer() != ESP_OK) {
        ESP_LOGW(TAG, "LED d'etat indisponible, le reste fonctionne");
    } else {
        led_etat(LED_RESEAU_PERDU);
    }

    /* Premier demarrage ou Wi-Fi efface : point d'acces. C'est la SEULE
       situation ou le boitier reste eveille sans limite, et elle est voulue --
       un pot qui dort pendant qu'on le configure serait infernal. */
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
        while (true) {
            vTaskDelay(pdMS_TO_TICKS(10000));
        }
    }
    ESP_LOGI(TAG, "Wi-Fi enregistre : '%s'", etat.ssid);

    sensor_config_t cfg = {
            .adc_gpio = 0,   /* broche 0 = seul ADC valide sur cette carte */
            .power_gpio = 5, /* alimentation pilotee : la sonde chauffe si elle reste alimentee */
            .inverse = true, /* Octopus EF04027 : la valeur monte en s'humidifiant */
            .cal_sec = 0,    /* point sec non mesure : le % n'est qu'une tendance */
            .cal_humide = 2510,
    };
    err = sensor_init(&cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "sensor_init : %s", esp_err_to_name(err));
        return;
    }

    bouton_init();

    cycle();

    /* Appairage : le geste doit etre fait PENDANT l'eveil, sinon il n'a pas de
       sens -- une fenetre qui s'ouvrirait en sommeil ne repondrait a personne.
       On laisse donc deux secondes pour un appui de 1,5 s. */
    if (bouton_attendre_long(1500, 2000)) {
        ESP_LOGW(TAG, "appui long : mode appairage 60 s");
        led_etat(LED_APPAIRAGE);
        if (appairage_noeud_demarrer() != ESP_OK) {
            ESP_LOGW(TAG, "surveillance d'appairage indisponible");
        }
        vTaskDelay(pdMS_TO_TICKS(60000));
    }

    /* MODE BANC : tant que le cable USB est branche, le noeud ne dort pas.
     *
     * Sur cette carte l'USB passe par le peripherique USB-Serial-JTAG du C6, qui
     * s'eteint en sommeil profond : le port COM disparait de l'ordinateur, le
     * journal devient illisible et le boitier n'est plus flashable. Un pot qu'on
     * ne peut plus reprendre sans aller debrancher le cable est un pot qu'on ne
     * developpe plus.
     *
     * Le sommeil ne s'engage donc que sur une alimentation sans donnees -- ce
     * qui est exactement le cas reel : un pot dans un pot de fleurs n'a pas de
     * cable USB. Sur la table, on garde la mesure toutes les 2 s, comme avant.
     */
    if (usb_serial_jtag_is_connected()) {
        ESP_LOGW(TAG, "USB connecte : mode banc, la mesure continue, pas de sommeil");
        boucle_de_banc();
    }

    /* Le sommeil ne prend jamais un arrosage en cours. */
    attendre_fin_arrosage();

    led_etat(LED_ETEINTE);
    ESP_LOGI(TAG, "sommeil %d s (reveil par le bouton possible)", REVEIL_S);

    /* Reveil par le bouton : sans cela, appuyer sur un pot endormi ne ferait
       rien du tout, et l'utilisateur conclurait que le boitier est mort. */
    esp_deep_sleep_enable_gpio_wakeup(1ULL << BOUTON_GPIO, ESP_GPIO_WAKEUP_GPIO_LOW);
    esp_sleep_enable_timer_wakeup((uint64_t)REVEIL_S * 1000000ULL);
    esp_deep_sleep_start();
}
