#include "sensor.h"

#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "esp_adc/adc_oneshot.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"

static const char *TAG = "sensor";

#define NVS_NAMESPACE "sensor"
#define NVS_CLE_CAL   "cal"

/* Calibration persistee : deux points bruts. */
typedef struct {
    uint16_t brut_sec;
    uint16_t brut_humide;
    uint16_t magic; /* protege contre une region NVS jamais ecrite */
} cal_t;

#define CAL_MAGIC 0xA5C3

static adc_oneshot_unit_handle_t s_adc;
static adc_channel_t s_canal;
static sensor_config_t s_cfg;

/* Correspondance GPIO -> canal ADC1 sur ESP32-C6 : ADC1_CHn = GPIOn (n = 0..6). */
static bool gpio_vers_canal(int gpio, adc_channel_t *out) {
    if (gpio < SENSOR_CANAL_MIN || gpio > SENSOR_CANAL_MAX) {
        return false;
    }
    *out = (adc_channel_t)gpio;
    return true;
}

esp_err_t sensor_init(const sensor_config_t *cfg) {
    if (cfg == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    memcpy(&s_cfg, cfg, sizeof(s_cfg));

    if (!gpio_vers_canal(cfg->adc_gpio, &s_canal)) {
        ESP_LOGE(TAG, "GPIO %d n'est pas un canal ADC1 valide (0..6)", cfg->adc_gpio);
        return ESP_ERR_INVALID_ARG;
    }

    if (cfg->power_gpio >= 0 && cfg->power_gpio != cfg->adc_gpio) {
        gpio_config_t g = {
                .pin_bit_mask = 1ULL << cfg->power_gpio,
                .mode = GPIO_MODE_OUTPUT,
                .pull_up_en = GPIO_PULLUP_DISABLE,
                .pull_down_en = GPIO_PULLDOWN_DISABLE,
                .intr_type = GPIO_INTR_DISABLE,
        };
        esp_err_t err = gpio_config(&g);
        if (err != ESP_OK) {
            return err;
        }
        /* Force maximale sur la broche d'alimentation.
           Le defaut du C6 est 20 mA (PAD_DRIVER=2) ; la sonde resistive en
           demande 35. A 20 mA la tension de sortie s'ecroule et la sonde
           mesure n'importe quoi -- typiquement une valeur basse et stable
           qu'on prendrait pour un sol sec. PAD_DRIVER=3 monte a 40 mA, la
           limite du C6 documentee au datasheet. */
        gpio_set_drive_capability(cfg->power_gpio, GPIO_DRIVE_CAP_3);
        gpio_set_level(cfg->power_gpio, 0);
    }

    adc_oneshot_unit_init_cfg_t i = {
            .unit_id = ADC_UNIT_1,
            .ulp_mode = ADC_ULP_MODE_DISABLE,
    };
    esp_err_t err = adc_oneshot_new_unit(&i, &s_adc);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "adc_oneshot_new_unit : %s", esp_err_to_name(err));
        return err;
    }

    adc_oneshot_chan_cfg_t c = {
            .atten = ADC_ATTEN_DB_12, /* plage 0..~3,3 V */
            .bitwidth = ADC_BITWIDTH_12,
    };
    err = adc_oneshot_config_channel(s_adc, s_canal, &c);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "adc_oneshot_config_channel : %s", esp_err_to_name(err));
        return err;
    }

    ESP_LOGI(TAG, "capteur pret : signal GPIO%d (canal %d), alim GPIO%d, %s", cfg->adc_gpio,
             (int)s_canal, cfg->power_gpio,
             cfg->inverse ? "sens inverse (monte en s'humidifiant)"
                          : "sens direct (descend en s'humidifiant)");
    return ESP_OK;
}

static esp_err_t alimenter(void) {
    if (s_cfg.power_gpio < 0) {
        return ESP_OK;
    }
    esp_err_t err = gpio_set_level(s_cfg.power_gpio, 1);
    if (err != ESP_OK) {
        return err;
    }
    vTaskDelay(pdMS_TO_TICKS(SENSOR_STABILISATION_MS));
    return ESP_OK;
}

static void couper(void) {
    if (s_cfg.power_gpio >= 0) {
        gpio_set_level(s_cfg.power_gpio, 0);
    }
}

static int cmp_u16(const void *a, const void *b) {
    uint16_t x = *(const uint16_t *)a;
    uint16_t y = *(const uint16_t *)b;
    return (x > y) - (x < y);
}

esp_err_t sensor_lire_brut(uint16_t *brut) {
    if (brut == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_adc == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    esp_err_t err = alimenter();
    if (err != ESP_OK) {
        couper();
        return err;
    }

    uint16_t ech[SENSOR_ECHANTILLONS];
    for (int i = 0; i < SENSOR_ECHANTILLONS; i++) {
        int v = 0;
        esp_err_t r = adc_oneshot_read(s_adc, s_canal, &v);
        if (r != ESP_OK) {
            couper();
            return r;
        }
        ech[i] = (uint16_t)v;
        vTaskDelay(pdMS_TO_TICKS(SENSOR_DELAI_MS));
    }
    couper();

    qsort(ech, SENSOR_ECHANTILLONS, sizeof(uint16_t), cmp_u16);

    uint16_t mini = ech[0];
    uint16_t maxi = ech[SENSOR_ECHANTILLONS - 1];
    /* Une panne se juge par rapport a la CALIBRATION, pas dans l'absolu.
     *
     * La lecon vient du terrain : avec une sonde calibree cal_sec = 0, un sol
     * sec rend 0-10 et l'ancienne garde (plancher fixe a 800) criait « sonde
     * absente » sur la lecture la plus juste du moment. A l'inverse, avec une
     * sonde dont le sec est a 2000, un 0 est bien une panne.
     *
     * On tolere donc 25 % de la plage de calibration de chaque cote (au moins
     * 150 comptes : l'ADC du C6 n'est pas fin), plus le rail haut qui trahit
     * une entree qui flotte. */
    int bas = (s_cfg.cal_sec < s_cfg.cal_humide) ? (int)s_cfg.cal_sec : (int)s_cfg.cal_humide;
    int haut = (s_cfg.cal_sec < s_cfg.cal_humide) ? (int)s_cfg.cal_humide : (int)s_cfg.cal_sec;
    int marge = (haut - bas) / 4;
    if (marge < 150) {
        marge = 150;
    }
    if (mini >= SENSOR_SEUIL_HAUT || maxi + marge < bas || mini > haut + marge) {
        ESP_LOGW(TAG, "sonde hors plage (min=%u max=%u, calibre %d-%d)", mini, maxi, bas, haut);
        return ESP_ERR_INVALID_RESPONSE;
    }

    uint32_t somme = 0;
    for (int i = 1; i < SENSOR_ECHANTILLONS - 1; i++) {
        somme += ech[i];
    }
    *brut = (uint16_t)(somme / (SENSOR_ECHANTILLONS - 2));
    return ESP_OK;
}

static esp_err_t charger_cal(cal_t *cal) {
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READONLY, &h);
    if (err != ESP_OK) {
        return err;
    }
    size_t taille = sizeof(*cal);
    err = nvs_get_blob(h, NVS_CLE_CAL, cal, &taille);
    nvs_close(h);
    if (err != ESP_OK) {
        return err;
    }
    if (taille != sizeof(*cal) || cal->magic != CAL_MAGIC) {
        return ESP_ERR_INVALID_VERSION;
    }
    return ESP_OK;
}

esp_err_t sensor_charger_config(sensor_config_t *cfg) {
    if (cfg == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    cal_t cal;
    esp_err_t err = charger_cal(&cal);
    if (err == ESP_OK) {
        cfg->cal_sec = cal.brut_sec;
        cfg->cal_humide = cal.brut_humide;
    }
    return err;
}

esp_err_t sensor_calibrer(uint16_t brut_sec, uint16_t brut_humide) {
    /* Deux points identiques ou trop proches : la droite serait verticale et
       le pourcentage sauterait de 0 a 100 au moindre bruit. On refuse. */
    int ecart = (int)brut_humide - (int)brut_sec;
    if (ecart < 0) {
        ecart = -ecart;
    }
    if (ecart < 300) {
        ESP_LOGE(TAG, "calibration refusee : ecart %d trop faible (min 300)", ecart);
        return ESP_ERR_INVALID_ARG;
    }

    cal_t cal = {
            .brut_sec = brut_sec,
            .brut_humide = brut_humide,
            .magic = CAL_MAGIC,
    };

    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_blob(h, NVS_CLE_CAL, &cal, sizeof(cal));
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);

    if (err == ESP_OK) {
        s_cfg.cal_sec = brut_sec;
        s_cfg.cal_humide = brut_humide;
        ESP_LOGI(TAG, "calibration enregistree : sec=%u humide=%u", brut_sec, brut_humide);
    }
    return err;
}

uint8_t sensor_brut_vers_pct(uint16_t brut) {
    int sec = (int)s_cfg.cal_sec;
    int humide = (int)s_cfg.cal_humide;

    if (humide == sec) {
        return 0; /* pas de calibration : mieux vaut 0 explicite qu'un faux pourcentage */
    }

    /* La formule ne suppose aucun sens : elle marche que le capteur monte ou
       descende en s'humidifiant, du moment que les deux points sont connus.
       C'est le signe de (humide - sec) qui porte l'information.
       Arrondi au plus proche, calcule sur des valeurs absolues : avec un
       denominateur negatif (capteur capacitif), un arrondi naif decale d'un
       point dans le mauvais sens. */
    int num = ((int)brut - sec) * 100;
    int den = humide - sec;
    int negatif = (num < 0) != (den < 0);
    int an = num < 0 ? -num : num;
    int ad = den < 0 ? -den : den;
    int pct = (an + ad / 2) / ad; /* valeur absolue du resultat */
    if (negatif) {
        pct = -pct;
    }
    if (pct < 0) {
        pct = 0;
    }
    if (pct > 100) {
        pct = 100;
    }
    return (uint8_t)pct;
}

esp_err_t sensor_lire_pct(uint8_t *pct) {
    if (pct == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_cfg.cal_humide == s_cfg.cal_sec) {
        return ESP_ERR_INVALID_STATE;
    }

    uint16_t brut = 0;
    esp_err_t err = sensor_lire_brut(&brut);
    if (err != ESP_OK) {
        return err;
    }
    *pct = sensor_brut_vers_pct(brut);
    return ESP_OK;
}
