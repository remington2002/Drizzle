#include "led.h"

#include "driver/rmt_tx.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "led";

/* Broche de la WS2812 sur cette carte. GPIO8 est aussi une broche de
   strapping : elle est lue au demarrage par la ROM, ce qui est sans effet une
   fois l'application lancee. */
#define LED_GPIO 8

/* Resolution du canal RMT. 10 MHz : un tic = 0,1 us, soit exactement la
   granularite du protocole WS2812 (0,3 us et 0,9 us). */
#define LED_RESOLUTION_HZ (10 * 1000 * 1000)

/* Intensites. Une WS2812 a 100 % dans une piece sombre est desagreable ; ces
   valeurs suffisent a lire l'etat a travers un boitier translucide. */
#define BLEU_R 0
#define BLEU_V 0
#define BLEU_B 64

#define VERT_R 0
#define VERT_V 48
#define VERT_B 0

#define ROUGE_R 64
#define ROUGE_V 0
#define ROUGE_B 0

#define BLANC_R 40
#define BLANC_V 40
#define BLANC_B 40

#define ORANGE_R 64
#define ORANGE_V 24
#define ORANGE_B 0

static rmt_channel_handle_t s_canal = NULL;
static rmt_encoder_handle_t s_codeur = NULL;
static volatile led_etat_t s_etat = LED_ETEINTE;
/* Etat a reprendre apres un eclat bref (vert, rouge). */
static volatile led_etat_t s_apres = LED_ETEINTE;

/* Envoie une couleur. L'ordre WS2812 est vert, rouge, bleu. */
static void envoyer(uint8_t r, uint8_t v, uint8_t b)
{
    if (s_canal == NULL || s_codeur == NULL) {
        return;
    }
    uint8_t octets[3] = { v, r, b };
    rmt_transmit_config_t tx = { .loop_count = 0 };
    if (rmt_transmit(s_canal, s_codeur, octets, sizeof(octets), &tx) != ESP_OK) {
        return;
    }
    /* On attend la fin : sans ca, deux appels rapproches se chevauchent et la
       LED affiche une couleur qui n'est ni l'une ni l'autre. */
    rmt_tx_wait_all_done(s_canal, 50);
}

static void respiration(uint8_t r, uint8_t v, uint8_t b)
{
    /* Monte de 0 a 1 en 1,5 s puis redescend : un souffle, pas un clignotement
       nerveux. 30 pas de 50 ms. */
    for (int i = 0; i <= 30; i++) {
        int k = (i <= 15) ? i : (30 - i);
        envoyer((uint8_t)(r * k / 15), (uint8_t)(v * k / 15), (uint8_t)(b * k / 15));
        vTaskDelay(pdMS_TO_TICKS(50));
        if (s_etat != LED_APPAIRAGE && s_etat != LED_DEFAUT &&
            s_etat != LED_DEMARRAGE) {
            return;
        }
    }
}

static void tache_led(void *arg)
{
    (void)arg;
    led_etat_t affiche = LED_ETEINTE;

    for (;;) {
        led_etat_t etat = s_etat;

        if (etat != affiche) {
            affiche = etat;
            switch (etat) {
            case LED_ETEINTE:
                envoyer(0, 0, 0);
                break;
            case LED_SUCCES:
                envoyer(VERT_R, VERT_V, VERT_B);
                break;
            case LED_REFUS:
                envoyer(ROUGE_R, ROUGE_V, ROUGE_B);
                break;
            default:
                break;
            }
        }

        switch (etat) {
        case LED_DEMARRAGE:
            respiration(BLANC_R, BLANC_V, BLANC_B);
            break;
        case LED_PORTAIL:
            /* 400 ms allume, 400 ms eteint : plus pressant qu'une respiration,
               parce qu'attendre une configuration est une impasse. */
            envoyer(BLEU_R, BLEU_V, BLEU_B);
            for (int i = 0; i < 4 && s_etat == LED_PORTAIL; i++) {
                vTaskDelay(pdMS_TO_TICKS(100));
            }
            if (s_etat != LED_PORTAIL) {
                break;
            }
            envoyer(0, 0, 0);
            for (int i = 0; i < 4 && s_etat == LED_PORTAIL; i++) {
                vTaskDelay(pdMS_TO_TICKS(100));
            }
            break;
        case LED_CONNECTE:
            /* Un eclat de 60 ms toutes les 10 s. La LED dit "je vis" sans
               faire veilleuse : une lueur verte permanente la nuit dans un
               salon est insupportable, et coute 10 mA en continu. */
            for (int i = 0; i < 100; i++) {
                if (s_etat != LED_CONNECTE) {
                    break;
                }
                vTaskDelay(pdMS_TO_TICKS(100));
            }
            if (s_etat == LED_CONNECTE) {
                envoyer(VERT_R, VERT_V, VERT_B);
                vTaskDelay(pdMS_TO_TICKS(60));
                envoyer(0, 0, 0);
            }
            break;
        case LED_APPAIRAGE:
            respiration(BLEU_R, BLEU_V, BLEU_B);
            break;
        case LED_DEFAUT:
            respiration(ORANGE_R, ORANGE_V, ORANGE_B);
            break;
        case LED_SUCCES:
            /* Vert fixe trois secondes, puis retour au repos : la confirmation
               n'a pas a rester affichee toute la nuit. */
            vTaskDelay(pdMS_TO_TICKS(3000));
            if (s_etat == LED_SUCCES) {
                s_etat = s_apres;
            }
            break;
        case LED_REFUS:
            for (int i = 0; i < 3; i++) {
                envoyer(ROUGE_R, ROUGE_V, ROUGE_B);
                vTaskDelay(pdMS_TO_TICKS(150));
                envoyer(0, 0, 0);
                vTaskDelay(pdMS_TO_TICKS(150));
            }
            if (s_etat == LED_REFUS) {
                s_etat = s_apres;
            }
            break;
        case LED_ETEINTE:
        default:
            vTaskDelay(pdMS_TO_TICKS(200));
            break;
        }
    }
}

esp_err_t led_demarrer(void)
{
    rmt_tx_channel_config_t cfg = {
        .gpio_num = LED_GPIO,
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = LED_RESOLUTION_HZ,
        .mem_block_symbols = 48,   /* une seule LED : 24 symboles suffisent */
        .trans_queue_depth = 2,
    };
    esp_err_t err = rmt_new_tx_channel(&cfg, &s_canal);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "canal RMT indisponible : %s", esp_err_to_name(err));
        return err;
    }

    /* Un octet WS2812 est encode bit a bit : 0 = 0,3 us haut / 0,9 us bas,
       1 = 0,9 us haut / 0,3 us bas. */
    rmt_bytes_encoder_config_t enc = {
        .bit0 = { .level0 = 1, .duration0 = 3, .level1 = 0, .duration1 = 9 },
        .bit1 = { .level0 = 1, .duration0 = 9, .level1 = 0, .duration1 = 3 },
        .flags = { .msb_first = 1 },
    };
    err = rmt_new_bytes_encoder(&enc, &s_codeur);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "codeur WS2812 indisponible : %s", esp_err_to_name(err));
        return err;
    }

    err = rmt_enable(s_canal);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "canal RMT non demarre : %s", esp_err_to_name(err));
        return err;
    }

    envoyer(0, 0, 0);

    BaseType_t ok = xTaskCreate(tache_led, "led", 3072, NULL, 2, NULL);
    if (ok != pdPASS) {
        ESP_LOGE(TAG, "tache LED non creee");
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG, "LED d'etat prete (WS2812, GPIO%d)", LED_GPIO);
    return ESP_OK;
}

void led_etat(led_etat_t etat)
{
    s_etat = etat;
}

void led_etat_bref(led_etat_t bref, led_etat_t apres)
{
    s_apres = apres;
    s_etat = bref;
}
