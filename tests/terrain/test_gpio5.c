/* Verifie que GPIO5 sort bien un niveau haut, sans materiel externe.

   Le strapping MTDI de GPIO5 est lu au demarrage par le bootloader ; s'il est
   reste bloque ou si la broche est detournee par une fonction par defaut
   (LP_UART_TXD, SPI MOSI), gpio_set_level ne produit rien de visible.
   Ce test force la sortie, attend, puis relit le registre de sortie ET fait
   clignoter la broche pour qu'un multimetre la voie a coup sur. */
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_log.h"

#define BROCHE 5
static const char *TAG = "test_gpio5";

void app_main(void) {
    gpio_config_t g = {
            .pin_bit_mask = 1ULL << BROCHE,
            .mode = GPIO_MODE_OUTPUT,
            .pull_up_en = GPIO_PULLUP_DISABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&g));

    ESP_LOGI(TAG, "clignotement : 3 s allume / 2 s eteint, en boucle");
    while (true) {
        gpio_set_level(BROCHE, 1);
        ESP_LOGI(TAG, "GPIO5 = 1  (relire : %d)", gpio_get_level(BROCHE));
        vTaskDelay(pdMS_TO_TICKS(3000));

        gpio_set_level(BROCHE, 0);
        ESP_LOGI(TAG, "GPIO5 = 0  (relire : %d)", gpio_get_level(BROCHE));
        vTaskDelay(pdMS_TO_TICKS(2000));
    }
}
