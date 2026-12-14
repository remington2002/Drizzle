#include "esp_adc/adc_oneshot.h"
#include "driver/gpio.h"
#include <stdlib.h>
#include <string.h>

static int g_valeur = 2048;
static int g_bruit = 0;
static unsigned g_seed = 12345;
static int g_niveau_gpio[64];

static int pseudo_aleatoire(void)
{
    g_seed = g_seed * 1103515245u + 12345u;
    return (int)((g_seed >> 16) & 0x7FFF);
}

void stub_adc_set_valeur(int v) { g_valeur = v; }
void stub_adc_set_bruit(int amplitude) { g_bruit = amplitude; }
int stub_gpio_get_level(int gpio) { return g_niveau_gpio[gpio & 63]; }

esp_err_t adc_oneshot_new_unit(const adc_oneshot_unit_init_cfg_t *cfg,
                               adc_oneshot_unit_handle_t *out)
{
    (void)cfg;
    static int bidon;
    *out = &bidon;
    return ESP_OK;
}

esp_err_t adc_oneshot_config_channel(adc_oneshot_unit_handle_t h,
                                     adc_channel_t ch,
                                     const adc_oneshot_chan_cfg_t *cfg)
{
    (void)h; (void)ch; (void)cfg;
    return ESP_OK;
}

esp_err_t adc_oneshot_read(adc_oneshot_unit_handle_t h, adc_channel_t ch, int *out)
{
    (void)h; (void)ch;
    if (g_bruit > 0) {
        *out = g_valeur + (pseudo_aleatoire() % (2 * g_bruit + 1)) - g_bruit;
    } else {
        *out = g_valeur;
    }
    if (*out < 0) *out = 0;
    if (*out > 4095) *out = 4095;
    return ESP_OK;
}

esp_err_t gpio_config(const gpio_config_t *cfg) { (void)cfg; return ESP_OK; }

esp_err_t gpio_set_level(int gpio, uint32_t level)
{
    g_niveau_gpio[gpio & 63] = (int)level;
    return ESP_OK;
}

int gpio_get_level(int gpio) { return g_niveau_gpio[gpio & 63]; }

/* Le stub enregistre la force demandee : un test peut verifier qu'on n'a pas
   mis DRIVE_CAP_3 sur une broche qui ne doit pas depasser 20 mA. */
static gpio_drive_cap_t g_force_gpio[64];

esp_err_t gpio_set_drive_capability(int gpio, gpio_drive_cap_t cap)
{
    if (gpio < 0 || gpio > 63 || cap > GPIO_DRIVE_CAP_3) {
        return ESP_ERR_INVALID_ARG;
    }
    g_force_gpio[gpio] = cap;
    return ESP_OK;
}

gpio_drive_cap_t stub_gpio_get_drive_cap(int gpio)
{
    return g_force_gpio[gpio & 63];
}
