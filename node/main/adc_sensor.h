#pragma once

#include <stdint.h>
#include "esp_err.h"

/** Nombre de lectures par mesure, et espacement entre deux lectures. */
#define SENSOR_LECTURES      32
#define SENSOR_DELAI_MS       2

/** Duree de stabilisation apres mise sous tension de la sonde. */
#define SENSOR_STABILISATION_MS 10

/** Limites de detection de sonde absente ou saturee. */
#define SENSOR_SEUIL_BAS      100
#define SENSOR_SEUIL_HAUT     3995

/**
 * Prepare l'ADC et les GPIO.
 * @param adc_gpio    broche de signal (ADC1 : GPIO0..GPIO6)
 * @param power_gpio  GPIO qui alimente la sonde, ou -1 pour alimentation permanente
 */
esp_err_t sensor_init(int adc_gpio, int power_gpio);

/** Allume la sonde, laisse stabiliser. */
esp_err_t sensor_alimenter(void);

/** Coupe l'alimentation de la sonde. */
void sensor_couper(void);

/**
 * Lit une valeur brute filtree.
 * Alimente, stabilise, prend SENSOR_LECTURES echantillons, ecarte le min et le max,
 * moyenne le reste, coupe l'alimentation.
 *
 * @return ESP_OK, ou ESP_ERR_INVALID_RESPONSE si la sonde est absente/saturee
 *         (toutes les lectures <= SENSOR_SEUIL_BAS ou >= SENSOR_SEUIL_HAUT).
 */
esp_err_t sensor_lire_brut(uint16_t *out);
