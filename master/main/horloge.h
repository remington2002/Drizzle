#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

/**
 * Heure reelle du maitre, synchronisee par NTP.
 *
 * Pourquoi c'est le maitre qui la porte : le pot dort 30 minutes sur 30, il ne
 * peut pas maintenir une horloge. Il envoie donc une mesure sans date, et le
 * maitre la date a la reception. L'interface affiche ensuite un age relatif
 * ("il y a 12 s") ou l'heure absolue si l'heure est connue.
 *
 * Sans synchronisation, l'heure part de 1970 : on refuse alors d'afficher une
 * date plutot que de mentir avec une date fausse.
 */

/** Demarre la synchronisation NTP. A appeler APRES la connexion Wi-Fi. */
esp_err_t horloge_demarrer(void);

/** L'heure est-elle fiable ? Faux tant que le premier echange NTP n'a pas
    abouti, et apres un redemarrage sans reseau. */
bool horloge_synchronisee(void);

/** Millisecondes depuis l'epoch, ou 0 si l'heure n'est pas fiable. */
int64_t horloge_epoch_ms(void);
