#pragma once

#include <stdbool.h>
#include "esp_err.h"

/* Identifiants MQTT. L'UTILISATEUR est public par nature (un nom d'utilisateur
   n'a de valeur que couple a un mot de passe). Le MOT DE PASSE, lui, est
   genere au premier demarrage et stocke en NVS : il ne doit jamais apparaitre
   dans le binaire publie (cf. secrets.h).
   Une seule source pour l'utilisateur : le broker le verifie, le client local
   s'en sert, le noeud l'utilise. Deux copies qui divergent donneraient un
   systeme ou plus rien ne se parle. */
#define MQTT_UTILISATEUR   "drizzle"
#define MQTT_PORT          1883
#define TOPIC_MESURES      "drizzle/pot/+/mesure"

/**
 * Verifie un en-tete HTTP "Authorization: Bearer <jeton>".
 *
 * @param entete_authorization valeur brute de l'en-tete, ou NULL
 * @param jeton_attendu        jeton correct
 * @return true si l'en-tete porte bien le bon jeton
 */
bool jeton_valide(const char *entete_authorization, const char *jeton_attendu);

/**
 * Demarre le broker MQTT embarque.
 *
 * Le broker tourne dans sa propre tache et ne rend jamais la main.
 * Idempotent : un second appel ne cree pas de seconde instance.
 */
esp_err_t broker_demarrer(void);

/**
 * Demarre le serveur HTTP qui sert l'interface web et l'API.
 *
 * @param jeton jeton d'acces attendu pour les routes /api
 */
esp_err_t http_demarrer(void);

/** Etat le plus grave parmi les pots, pour la LED du boitier.
 *
 *  L'ordre suit la gravite : excess d'eau (on est en train de tuer la plante)
 *  > soif (il faut agir) > arrosage en cours > pot muet (on ne sait pas)
 *  > tout va bien.
 */
int pots_etat_led(void);

/**
 * Met a jour l'etat d'un pot, appele a chaque mesure recue par MQTT.
 *
 * Cree le pot s'il est inconnu. Le nom sert de cle.
 */
esp_err_t etat_maj(const char *nom, int humidite, int brut, bool arrosage);
