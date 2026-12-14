#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "config.h"

/** Ce que le maitre doit faire pour un pot, a un instant donne. */
typedef enum {
    ACTION_RIEN = 0,     /* sol correct, ou hysteresis non franchie */
    ACTION_ARROSER,      /* sol trop sec : lancer la pompe */
    ACTION_SKIP_MAJ,     /* une mise a jour est due : ne rien arroser maintenant */
} action_t;

/**
 * Decide de l'action a mener sur un pot.
 *
 * `maj_due` a priorite absolue : une pompe qui tourne pendant un flash ne
 * s'arrete pas toute seule, et le noeud ne dort jamais pendant un arrosage.
 *
 * Le seuil est strictement inferieur : a `seuil_arrosage` pile on ne fait
 * rien. Sans cette borne, un sol stable au seuil relancerait la pompe a
 * chaque reveil.
 */
action_t decide_action(const pot_config_t *cfg, uint8_t pct, bool maj_due);
