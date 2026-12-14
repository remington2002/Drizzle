#include "adc_sensor.h"

#include <stdlib.h>
#include "esp_log.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "sensor";

static adc_oneshot_unit_handle_t s_adc;
static adc_channel_t s_canal;
static int s_power_gpio = -1;
static int s_adc_gpio = -1;

/* Correspondance GPIO -> canal ADC1, valable sur ESP32-C6 (ADC1 = GPIO0..GPIO6). */
static bool gpio_vers_canal(int gpio, adc_channel_t *out)
{
    if (gpio < 0 || gpio > 6) {
        return false;
    }
    *out = (adc_channel_t)gpio;   /* ADC1_CH0 = GPIO0, CH1 = GPIO1, ... */
    return true;
}

esp_err_t sensor_init(int adc_gpio, int power_gpio)
{
    s_adc_gpio = adc_gpio;
    s_power_gpio = power_gpio;

    if (!gpio_vers_canal(adc_gpio, &s_canal)) {
        ESP_LOGE(TAG, "GPIO %d n'est pas un canal ADC1 valide (0..6)", adc_gpio);
        return ESP_ERR_INVALID_ARG;
    }

    /* La broche de puissance : sortie, a l'etat bas (sonde hors tension) */
    if (power_gpio >= 0 && power_gpio != adc_gpio) {
        gpio_config_t cfg = {
            .pin_bit_mask = 1ULL << power_gpio,
            .mode = GPIO_MODE_OUTPUT,
            .pull_up_en = GPIO_PULLUP_DISABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type = GPIO_INTR_DISABLE,
        };
        esp_err_t err = gpio_config(&cfg);
        if (err != ESP_OK) {
            return err;
        }
        gpio_set_level(power_gpio, 0);
    }

    adc_oneshot_unit_init_cfg_t init = {
        .unit_id = ADC_UNIT_1,
        .ulp_mode = ADC_ULP_MODE_DISABLE,
    };
    esp_err_t err = adc_oneshot_new_unit(&init, &s_adc);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "adc_oneshot_new_unit : %s", esp_err_to_name(err));
        return err;
    }

    /* Attenuation 12 dB : plage complete ~0..3,1 V, ce qu'il faut pour une sonde
       alimentee en 3,3 V dont la sortie va jusqu'a ~2,8 V. */
    adc_oneshot_chan_cfg_t chan = {
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_12,
    };
    err = adc_oneshot_config_channel(s_adc, s_canal, &chan);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "adc_oneshot_config_channel : %s", esp_err_to_name(err));
        return err;
    }

    ESP_LOGI(TAG, "ADC pret : signal GPIO%d (canal %d), puissance GPIO%d",
             adc_gpio, (int)s_canal, power_gpio);
    return ESP_OK;
}

esp_err_t sensor_alimenter(void)
{
    if (s_power_gpio < 0) {
        return ESP_OK;   /* alimentation permanente : rien a faire */
    }
    esp_err_t err = gpio_set_level(s_power_gpio, 1);
    if (err != ESP_OK) {
        return err;
    }
    vTaskDelay(pdMS_TO_TICKS(SENSOR_STABILISATION_MS));
    return ESP_OK;
}

void sensor_couper(void)
{
    if (s_power_gpio >= 0) {
        gpio_set_level(s_power_gpio, 0);
    }
}

/* Comparaison pour qsort : on ecarte le min et le max avant de moyenner. */
static int cmp_uint16(const void *a, const void *b)
{
    uint16_t x = *(const uint16_t *)a;
    uint16_t y = *(const uint16_t *)b;
    if (x < y) return -1;
    if (x > y) return 1;
    return 0;
}

esp_err_t sensor_lire_brut(uint16_t *out)
{
    if (out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_adc == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    esp_err_t err = sensor_alimenter();
    if (err != ESP_OK) {
        sensor_couper();
        return err;
    }

    /* Echantillons bruts */
    uint16_t ech[SENSOR_LECTURES];
    for (int i = 0; i < SENSOR_LECTURES; i++) {
        int brut = 0;
        esp_err_t r = adc_oneshot_read(s_adc, s_canal, &brut);
        if (r != ESP_OK) {
            sensor_couper();
            return r;
        }
        ech[i] = (uint16_t)brut;
        vTaskDelay(pdMS_TO_TICKS(SENSOR_DELAI_MS));
    }

    sensor_couper();

    qsort(ech, SENSOR_LECTURES, sizeof(uint16_t), cmp_uint16);

    /* Sonde absente ou saturee : toutes les lectures au plancher ou au plafond.
       Ce n'est PAS une mesure (« sec »), c'est une panne. */
    uint16_t min = ech[0];
    uint16_t max = ech[SENSOR_LECTURES - 1];
    if (max <= SENSOR_SEUIL_BAS || min >= SENSOR_SEUIL_HAUT) {
        ESP_LOGW(TAG, "sonde absente ou saturee (min=%u max=%u)", min, max);
        return ESP_ERR_INVALID_RESPONSE;
    }

    /* Ecarte le min et le max, moyenne le reste */
    uint32_t somme = 0;
    for (int i = 1; i < SENSOR_LECTURES - 1; i++) {
        somme += ech[i];
    }
    *out = (uint16_t)(somme / (SENSOR_LECTURES - 2));
    return ESP_OK;
}
