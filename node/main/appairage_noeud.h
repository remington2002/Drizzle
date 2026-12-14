#pragma once

#include "esp_err.h"

/**
 * Appairage du pot : demande ses identifiants MQTT au maitre.
 *
 * Un pot neuf n'a aucun mot de passe : le broker le refuserait. Il le demande
 * donc au maitre, mais seulement sur un geste physique -- appui long sur son
 * propre bouton. Le maitre ne repond que si SON bouton vient d'etre presse.
 *
 * Deux gestes, deux boitiers : c'est ce qui rend l'operation sure. Un appareil
 * qui balaierait le reseau n'obtiendrait jamais de reponse.
 */

/** Duree de l'appui necessaire, en millisecondes. */
#define APPAIRAGE_APPUI_MS 3000

/** Adresse du maitre. Sera decouverte par mDNS en v2 ; fixe pour l'instant.
 *
 * Exemple seulement : remplacer par l'adresse reelle du maitre sur votre
 * reseau (elle s'affiche sur son port serie au demarrage). */
#define APPAIRAGE_HOTE "192.168.1.100"

/** Lance l'attente du geste et l'appairage. */
esp_err_t appairage_noeud_demarrer(void);
