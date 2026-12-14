#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

/**
 * Appairage d'un pot : transmission du mot de passe MQTT.
 *
 * LE PROBLEME
 * Le mot de passe MQTT n'est plus compile dans le firmware (il se lirait avec
 * `strings` sur un .bin publie). Le maitre le genere au premier demarrage.
 * Mais un pot neuf ne le connait pas : sans lui, le broker refuse ses mesures.
 *
 * POURQUOI PAR HTTP ET PAS PAR MQTT
 * Un pot sans mot de passe ne peut pas se connecter au broker -- il ne
 * pourrait donc jamais le demander par MQTT. On pourrait l'autoriser en
 * anonyme, mais le broker embarque ne sait pas restreindre les topics d'un
 * client (le port mosquitto n'expose aucun ACL) : un anonyme pourrait aussi
 * publier de fausses mesures. L'appairage prend donc un chemin a part, HTTP,
 * qui ne fait qu'une chose et qui n'ouvre que pendant une fenetre.
 *
 * LE PARCOURS
 *   1. Appui LONG (3 s) sur le bouton du MAITRE  -> fenetre ouverte 120 s
 *   2. Appui LONG (3 s) sur le bouton du POT     -> il appelle POST /appairage
 *   3. Le maitre repond le mot de passe, uniquement si la fenetre est ouverte
 *   4. Le pot l'enregistre en NVS et redemarre son client MQTT
 *
 * POURQUOI PAS UN POT QUI GENERE LE SECRET
 * Un pot n'est qu'un client. S'il generait le secret, deux demarrages
 * simultanes en creeraient deux, et un pot neuf devrait demander le secret a
 * « qui repond » -- c'est-a-dire a n'importe qui. L'autorite reste dans le
 * maitre, et le geste physique l'authentifie.
 */

/** Duree d'ouverture de la fenetre, en secondes. */
#define APPAIRAGE_FENETRE_S 120

/** Duree de l'appui sur les boutons, en millisecondes. */
#define APPAIRAGE_APPUI_MS  3000

/** Ouvre la fenetre pour APPAIRAGE_FENETRE_S secondes. */
void appairage_ouvrir_fenetre(void);

/** Vrai si la fenetre est ouverte en ce moment. */
bool appairage_fenetre_ouverte(void);

/** Secondes restantes, 0 si fermee. */
int appairage_secondes_restantes(void);

/** Ferme la fenetre immediatement. */
void appairage_fermer_fenetre(void);

/** Lance l'attente du geste sur le bouton du maitre. */
esp_err_t appairage_demarrer(void);
