#pragma once

#include <stdbool.h>

#include "esp_err.h"

/*
 * Reglages du maitre, ceux que l'utilisateur peut changer depuis l'interface.
 *
 * Volontairement peu nombreux. Chaque reglage ajoute une facon de mal
 * configurer un boitier qui doit arroser seul pendant des mois : on n'ouvre
 * que ce qui a un usage reel.
 *
 * Stockes en NVS : un reglage qui ne survit pas au redemarrage n'est pas un
 * reglage, c'est une blague.
 */

/** Charge les reglages (defauts si la NVS est vide). */
esp_err_t reglages_demarrer(void);

/** Vrai si le maitre verifie tout seul les nouvelles versions. Defaut : oui. */
bool reglages_maj_auto(void);

/** Enregistre l'interrupteur de mise a jour automatique. */
esp_err_t reglages_definir_maj_auto(bool actif);
