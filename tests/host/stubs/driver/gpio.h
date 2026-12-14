#pragma once
/* Stub GPIO pour tests host. */
#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

typedef enum { GPIO_MODE_INPUT = 1, GPIO_MODE_OUTPUT = 2,
               GPIO_MODE_INPUT_OUTPUT = 3 } gpio_mode_t;
typedef enum { GPIO_PULLUP_DISABLE = 0, GPIO_PULLUP_ENABLE = 1 } gpio_pullup_t;
typedef enum { GPIO_PULLDOWN_DISABLE = 0, GPIO_PULLDOWN_ENABLE = 1 } gpio_pulldown_t;
typedef enum { GPIO_INTR_DISABLE = 0 } gpio_int_type_t;

/* Force d'entrainement d'une sortie. Le vrai C6 en a quatre ; le stub n'en a
   besoin que pour compiler et pour verifier qu'on ne depasse pas la limite. */
typedef enum {
    GPIO_DRIVE_CAP_0 = 0,
    GPIO_DRIVE_CAP_1 = 1,
    GPIO_DRIVE_CAP_2 = 2,
    GPIO_DRIVE_CAP_3 = 3,
} gpio_drive_cap_t;

typedef struct {
    uint64_t pin_bit_mask;
    gpio_mode_t mode;
    gpio_pullup_t pull_up_en;
    gpio_pulldown_t pull_down_en;
    gpio_int_type_t intr_type;
} gpio_config_t;

esp_err_t gpio_config(const gpio_config_t *cfg);
esp_err_t gpio_set_level(int gpio, uint32_t level);
int gpio_get_level(int gpio);
esp_err_t gpio_set_drive_capability(int gpio, gpio_drive_cap_t cap);

/* Pilotage du stub */
int stub_gpio_get_level(int gpio);
gpio_drive_cap_t stub_gpio_get_drive_cap(int gpio);
