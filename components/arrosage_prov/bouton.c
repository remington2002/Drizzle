#include "bouton.h"

#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "prov.h"

static const char *TAG = "bouton";

/* BOOT est actif a l'etat bas sur les cartes ESP32-C6 : au repos la broche est
   tiree vers le haut, appuyer la met a la masse. */
static const int NIVEAU_APPUI = 0;

/* Periode d'echantillonnage. 20 ms : assez fin pour ne pas rater un appui de
   40 ms, assez large pour ne rien couter en consommation. */
#define PERIODE_MS 20

static int64_t maintenant_ms(void) {
    return esp_timer_get_time() / 1000;
}

esp_err_t bouton_init(void) {
    gpio_config_t cfg = {
            .pin_bit_mask = 1ULL << BOUTON_GPIO,
            .mode = GPIO_MODE_INPUT,
            .pull_up_en = GPIO_PULLUP_ENABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type = GPIO_INTR_DISABLE,
    };
    return gpio_config(&cfg);
}

bool bouton_appuye(void) {
    return gpio_get_level(BOUTON_GPIO) == NIVEAU_APPUI;
}

/* Mesure un appui : attend le relachement et retourne sa duree en ms.
   Bloque tant que le doigt reste pose, mais borne par un plafond : un bouton
   coince ou casse ne doit pas figer le boitier indefiniment. */
/* Plafond : la mesure s'arrete la, mais l'appui peut continuer. Le drapeau
   ci-dessous le dit, et c'est capital : sans lui, un appui long de 3,6 s etait
   mesure 3000 ms, puis le doigt ENCORE POSE etait pris pour un second appui
   de 600 ms. Resultat, un appui long etait lu comme un double appui : le
   maitre forcait le portail et quittait le reseau au lieu d'ouvrir la fenetre
   d'appairage. */
static bool s_appui_plafonne = false;

static int64_t mesurer_appui(int plafond_ms) {
    int64_t debut = maintenant_ms();
    s_appui_plafonne = false;
    while (bouton_appuye()) {
        if ((maintenant_ms() - debut) >= plafond_ms) {
            ESP_LOGW(TAG, "appui interminable : bouton coince ?");
            s_appui_plafonne = true;
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(PERIODE_MS));
    }
    return maintenant_ms() - debut;
}

bool bouton_attendre_double(int delai_max_ms) {
    if (bouton_init() != ESP_OK) {
        ESP_LOGE(TAG, "broche du bouton indisponible");
        return false;
    }

    int64_t depart = maintenant_ms();

    for (;;) {
        if (delai_max_ms > 0 && (maintenant_ms() - depart) >= delai_max_ms) {
            ESP_LOGI(TAG, "attente du bouton expiree");
            return false;
        }

        /* Premier appui : on attend qu'il commence. */
        if (!bouton_appuye()) {
            vTaskDelay(pdMS_TO_TICKS(PERIODE_MS));
            continue;
        }

        int64_t d1 = mesurer_appui(BOUTON_APPUI_MAX_MS);
        if (s_appui_plafonne) {
            /* C'est un appui LONG (fenetre d'appairage), pas un double. On
               laisse l'autre tache le traiter et on attend le relachement. */
            ESP_LOGI(TAG,
                     "appui de %lld ms : trop long pour un double, trop court pour un appairage",
                     (long long)d1);
            while (bouton_appuye()) {
                vTaskDelay(pdMS_TO_TICKS(PERIODE_MS));
            }
            continue;
        }
        if (d1 < BOUTON_APPUI_MIN_MS) {
            /* Trop bref : rebond de contact. On repart, sans compter. */
            continue;
        }

        /* Second appui : doit arriver dans la fenetre. */
        int64_t fin_fenetre = maintenant_ms() + BOUTON_ENTRE_APPUIS_MS;
        while (maintenant_ms() < fin_fenetre && !bouton_appuye()) {
            vTaskDelay(pdMS_TO_TICKS(PERIODE_MS));
        }

        if (!bouton_appuye()) {
            ESP_LOGI(TAG, "un seul appui : ignore");
            continue;
        }

        int64_t d2 = mesurer_appui(BOUTON_APPUI_MAX_MS);
        if (s_appui_plafonne) {
            /* Deuxieme appui tenu trop longtemps : ce n'est pas un double. */
            ESP_LOGI(TAG, "second appui trop long : pas un double");
            while (bouton_appuye()) {
                vTaskDelay(pdMS_TO_TICKS(PERIODE_MS));
            }
            continue;
        }
        if (d2 < BOUTON_APPUI_MIN_MS) {
            continue;
        }

        ESP_LOGW(TAG, "double appui (%lld + %lld ms) : ouverture du portail", (long long)d1,
                 (long long)d2);
        return true;
    }
}

bool bouton_attendre_long(int duree_min_ms, int delai_max_ms) {
    int64_t depart = maintenant_ms();
    for (;;) {
        if (delai_max_ms > 0 && (maintenant_ms() - depart) >= delai_max_ms) {
            return false;
        }
        if (!bouton_appuye()) {
            vTaskDelay(pdMS_TO_TICKS(PERIODE_MS));
            continue;
        }
        int64_t d = mesurer_appui(duree_min_ms + 5000);
        if (d >= duree_min_ms) {
            ESP_LOGW(TAG, "appui long (%lld ms)", (long long)d);
            return true;
        }
    }
}

/* Tache de fond : un double appui en fonctionnement normal demande l'ouverture
   du portail. Elle ne fait rien tant qu'aucun geste n'est detecte. */
static void tache_surveillance(void *arg) {
    (void)arg;
    for (;;) {
        if (!bouton_attendre_double(0)) {
            /* bouton_attendre_double(0) ne rend la main que sur un double
               appui ; on ne devrait pas arriver ici. On patiente pour ne pas
               boucler a vide si c'etait le cas. */
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }

        /* Cas 3 et 4 de la spec : pas de portail pendant un arrosage ou une
           ecriture de flash. On refuse poliment et on reprend la veille. */
        if (!prov_portail_possible()) {
            ESP_LOGW(TAG, "portail refuse : operation en cours");
            continue;
        }

        prov_demander_portail();
    }
}

esp_err_t bouton_surveiller(void) {
    if (bouton_init() != ESP_OK) {
        return ESP_FAIL;
    }
    /* Pile de 3072 o : la tache empile peu, mais elle appelle prov_demander_
       portail qui peut allouer. Une pile trop juste ferait un plantage
       silencieux, plus dur a diagnostiquer qu'un refus. */
    BaseType_t ok = xTaskCreate(tache_surveillance, "bouton", 3072, NULL, 3, NULL);
    return ok == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}
