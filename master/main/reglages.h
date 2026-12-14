#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

/*
 * Reglages persistants du maitre.
 *
 * Un reglage qui ne survit pas au redemarrage n'est pas un reglage, c'est une
 * blague : tout ce qui est modifiable depuis l'interface est ecrit en NVS.
 */

esp_err_t reglages_demarrer(void);

/** Interrupteur general de la verification automatique des mises a jour. */
bool reglages_maj_auto(void);
esp_err_t reglages_definir_maj_auto(bool actif);

/*
 * Jours de verification, en masque de bits indexe par tm_wday (bit 0 =
 * dimanche, bit 6 = samedi) -- la meme numerotation que localtime, pour ne pas
 * avoir a traduire entre deux conventions.
 *
 * 0x7F = tous les jours. Un masque a zero veut dire « aucun jour » : la
 * verification automatique ne tourne plus, meme si l'interrupteur est arme.
 * C'est voulu : decocher les sept cases est une facon claire de dire non.
 */
uint8_t reglages_maj_jours(void);
esp_err_t reglages_definir_maj_jours(uint8_t masque);

/** Heure locale de la verification, 0-23. */
uint8_t reglages_maj_heure(void);
esp_err_t reglages_definir_maj_heure(uint8_t heure);
