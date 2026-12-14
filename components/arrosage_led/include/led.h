#pragma once

#include <stdint.h>

#include "esp_err.h"

/**
 * LED d'etat du boitier.
 *
 * La carte ESP32-C6 Super Mini porte une WS2812 RGB sur GPIO8 (une LED simple
 * sur GPIO15 n'est pas utilisee : une seule couleur ne dit pas la meme chose
 * qu'un clignotement).
 *
 * PERIMETRE : uniquement le RESEAU et l'APPAIRAGE. La LED ne parle jamais de
 * l'humidite ni de l'arrosage : ce sont des informations qui vivent dans
 * l'interface web, pas sur un boitier qu'on regarde a trois metres. Une LED
 * qui melange reseau et agronomie ne repond plus a la question qu'on se pose
 * devant elle : « est-ce que ce truc est joignable ? »
 *
 * Deux roles, meme palette :
 *
 *   Etat                 Maitre                      Client (noeud)
 *   vert fixe            connecte au reseau local    peut joindre le maitre
 *   bleu respirant       point d'acces ouvert        point d'acces ouvert
 *   rouge fixe           ni reseau ni point d'acces
 *   bleu clignotant      appairage en cours
 *   vert clignotant      appairage reussi (3 s, puis retour a l'etat de base)
 *   rouge clignotant     appairage refuse (3 s, puis retour a l'etat de base)
 */

/** Etats affichables. L'intensite est volontairement basse : une WS2812 a
 *  pleine puissance dans un salon, la nuit, est agressive. */
typedef enum {
    LED_ETEINTE = 0,
    LED_RESEAU_OK,        /* vert fixe */
    LED_AP_OUVERT,        /* bleu respirant */
    LED_RESEAU_PERDU,     /* rouge fixe */
    LED_APPAIRAGE,        /* bleu clignotant */
    LED_APPAIRAGE_OK,     /* vert clignotant, bref */
    LED_APPAIRAGE_ECHEC,  /* rouge clignotant, bref */
} led_etat_t;

/** Initialise la broche et lance la tache d'animation. */
esp_err_t led_demarrer(void);

/** Change l'etat affiche. Sans effet si la LED n'a pas pu demarrer. */
void led_etat(led_etat_t etat);

/** Affiche un etat bref (appairage reussi ou refuse), puis revient a `apres`.
 *
 *  Un appairage reussi ouvre ou ferme une fenetre : la confirmation ne doit pas
 *  effacer l'information de contexte. On veut « c'est bon » ET « la fenetre est
 *  toujours ouverte » (ou « le boitier est toujours joignable »), pas l'un ou
 *  l'autre.
 */
void led_etat_bref(led_etat_t bref, led_etat_t apres);
