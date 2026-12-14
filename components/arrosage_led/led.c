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

/* Violet = point d'acces Wi-Fi. Le bleu etait deja pris par la fenetre
   d'appairage : deux etats qui demandent deux gestes differents ne peuvent pas
   avoir la meme couleur. */
#define VIOLET_R 48
#define VIOLET_V 0
#define VIOLET_B 48

#define CYAN_R 0
#define CYAN_V 40
#define CYAN_B 40

#define ORANGE_R 64
#define ORANGE_V 24
#define ORANGE_B 0

static rmt_channel_handle_t s_canal = NULL;
static rmt_encoder_handle_t s_codeur = NULL;
static volatile led_etat_t s_etat = LED_ETEINTE;
/* Etat a reprendre apres un eclat bref (vert, rouge). */
static volatile led_etat_t s_apres = LED_ETEINTE;
/* Ce que disent les pots, en attente : affiche seulement quand aucun etat de
   connexion n'a la main. */
static volatile led_etat_t s_pots = LED_ETEINTE;
static volatile bool s_connexion = true;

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

/* Etats qui ont la main sur l'etat des pots. */
static bool est_connexion(led_etat_t e)
{
    return e == LED_DEMARRAGE || e == LED_PORTAIL || e == LED_APPAIRAGE ||
           e == LED_SUCCES || e == LED_REFUS || e == LED_DEFAUT;
}

/* Rend la main aux pots, ou reprend l'etat demande. */
static void reprendre(void)
{
    if (s_apres == LED_CONNECTE || s_apres == LED_ETEINTE) {
        s_connexion = false;
        s_etat = s_pots;
    } else {
        s_etat = s_apres;
        s_connexion = est_connexion(s_apres);
    }
}

static void respiration(uint8_t r, uint8_t v, uint8_t b, led_etat_t pour)
{
    /* Monte de 0 a 1 en 1,5 s puis redescend : un souffle, pas un clignotement
       nerveux. 30 pas de 50 ms. */
    for (int i = 0; i <= 30; i++) {
        int k = (i <= 15) ? i : (30 - i);
        envoyer((uint8_t)(r * k / 15), (uint8_t)(v * k / 15), (uint8_t)(b * k / 15));
        vTaskDelay(pdMS_TO_TICKS(50));
        if (s_etat != pour) {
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
        case LED_PORTAIL:
            /* 400 ms allume, 400 ms eteint : plus pressant qu'une respiration,
               parce qu'attendre une configuration est une impasse. */
            envoyer(VIOLET_R, VIOLET_V, VIOLET_B);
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
            respiration(BLEU_R, BLEU_V, BLEU_B, LED_APPAIRAGE);
            break;
        case LED_DEMARRAGE:
            respiration(BLANC_R, BLANC_V, BLANC_B, LED_DEMARRAGE);
            break;
        case LED_DEFAUT:
        case LED_SOIF:
            respiration(ORANGE_R, ORANGE_V, ORANGE_B, etat);
            break;
        case LED_TROP_HUMIDE:
            respiration(ROUGE_R, ROUGE_V, ROUGE_B, LED_TROP_HUMIDE);
            break;
        case LED_ARROSAGE:
            respiration(CYAN_R, CYAN_V, CYAN_B, LED_ARROSAGE);
            break;
        case LED_POT_MUET:
            /* Deux eclats secs toutes les 5 s : "je ne recoit plus rien",
               distinct d'une respiration qui dirait "je travaille". */
            for (int j = 0; j < 2; j++) {
                envoyer(ORANGE_R, ORANGE_V, ORANGE_B);
                vTaskDelay(pdMS_TO_TICKS(90));
                envoyer(0, 0, 0);
                vTaskDelay(pdMS_TO_TICKS(140));
            }
            for (int i = 0; i < 47 && s_etat == LED_POT_MUET; i++) {
                vTaskDelay(pdMS_TO_TICKS(100));
            }
            break;
        case LED_SUCCES:
            /* Vert fixe trois secondes, puis retour au repos : la confirmation
               n'a pas a rester affichee toute la nuit. */
            vTaskDelay(pdMS_TO_TICKS(3000));
            if (s_etat == LED_SUCCES) {
                reprendre();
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
                reprendre();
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
    if (etat == LED_CONNECTE || etat == LED_ETEINTE) {
        /* Fin d'un etat de connexion : les pots reprennent la parole. */
        s_connexion = false;
        s_etat = s_pots;
        return;
    }
    s_etat = etat;
    s_connexion = est_connexion(etat);
}

void led_pots(led_etat_t etat)
{
    s_pots = etat;
    if (!s_connexion) {
        s_etat = etat;
    }
}

void led_etat_bref(led_etat_t bref, led_etat_t apres)
{
    s_apres = apres;
    s_etat = bref;
}
