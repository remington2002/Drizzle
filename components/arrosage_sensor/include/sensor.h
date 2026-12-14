#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

/*
 * Interface de lecture d'un capteur d'humidite.
 *
 * Objectif : decoupler le reste du firmware du type de capteur. Resistif,
 * capacitif, TDR : seule l'implementation change, les appelants non.
 *
 * Chaque capteur a ses caracteristiques propres (tolerance des composants,
 * offset de l'ADC, oxydation). Les valeurs brutes ne sont donc PAS comparables
 * d'une sonde a l'autre : le reste du firmware raisonne en pourcentage, via
 * la calibration stockee en NVS.
 */

/* Nombre de canaux ADC1 exploitables sur ESP32-C6 (GPIO0..GPIO6). */
#define SENSOR_CANAL_MIN 0
#define SENSOR_CANAL_MAX 6

/* Nombre d'echantillons par mesure, et espacement entre deux echantillons. */
#define SENSOR_ECHANTILLONS      32
#define SENSOR_DELAI_MS           2

/* Temps de stabilisation apres mise sous tension du capteur.
   50 ms et non 10 : quand l'alimentation est pilotee par un GPIO, toute la
   capacite d'entree doit se charger avant que la premiere conversion soit
   juste. Une lecture trop precoce donne une valeur basse et instable, qu'on
   prendrait a tort pour un sol sec. */
#define SENSOR_STABILISATION_MS  50

/* Valeurs brutes considerees comme une panne, pas comme une mesure.
 *
 * Un plancher fixe a 800 a longtemps rejete les sols secs : avec la sonde
 * Octopus EF04027, calibree cal_sec = 0 (le sec est en bas), une sonde dans
 * l'air rend 0-10 et le firmware criait « sonde absente » alors que c'etait la
 * mesure la plus juste du moment. Le plancher supposait une sonde dont le sec
 * est en haut.
 *
 * Seul le rail haut signale une panne : c'est la seule chose qu'une entree qui
 * flotte fait de facon fiable. En bas, une sonde seche et un fil coupe donnent
 * la meme tension -- les distinguer demanderait un capteur qui n'existe pas
 * ici. On prefere donc une mesure a 0 % (vrai : le sol est sec) a une fausse
 * panne qui empeche d'arroser. */
#define SENSOR_SEUIL_HAUT      4050    /* au dessus : sonde debranchee ou saturee */

typedef struct {
    int adc_gpio;      /* broche de signal, doit etre un canal ADC1 (0..6) */
    int power_gpio;    /* GPIO qui alimente le capteur, -1 pour alimentation permanente */
    bool inverse;      /* true si la valeur brute MONTE quand le sol s'humidifie */
    uint16_t cal_sec;  /* valeur brute en milieu sec, mesuree a la calibration */
    uint16_t cal_humide; /* valeur brute en milieu humide */
} sensor_config_t;

/** Prepare l'ADC et les GPIO du capteur. */
esp_err_t sensor_init(const sensor_config_t *cfg);

/**
 * Lit le capteur et renvoie un pourcentage d'humidite, 0..100.
 *
 * Alimente le capteur, laisse stabiliser, prend SENSOR_ECHANTILLONS mesures,
 * ecarte la plus basse et la plus haute, moyenne le reste, coupe l'alimentation.
 *
 * @param pct recevra 0..100
 * @return ESP_OK, ESP_ERR_INVALID_RESPONSE si la sonde est absente ou saturee,
 *         ESP_ERR_INVALID_STATE si la calibration n'est pas faite.
 */
esp_err_t sensor_lire_pct(uint8_t *pct);

/** Lit la valeur brute filtree, sans conversion. Utile au diagnostic. */
esp_err_t sensor_lire_brut(uint16_t *brut);

/**
 * Calibration deux points : on fournit deux mesures brutes faites dans deux
 * milieux connus, la fonction en deduit la droite et la stocke en NVS.
 *
 * @param brut_sec     valeur brute en milieu sec
 * @param brut_humide  valeur brute en milieu humide
 */
esp_err_t sensor_calibrer(uint16_t brut_sec, uint16_t brut_humide);

/** Charge la configuration sauvegardee. */
esp_err_t sensor_charger_config(sensor_config_t *cfg);

/** Convertit une valeur brute en pourcentage selon la calibration stockee. */
uint8_t sensor_brut_vers_pct(uint16_t brut);
