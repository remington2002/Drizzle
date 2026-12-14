#pragma once

#include <stdint.h>

#include "esp_err.h"

/**
 * LED d'etat du boitier.
 *
 * La carte ESP32-C6 Super Mini porte une WS2812 RGB sur GPIO8 (une LED simple
 * sur GPIO15 n'est pas utilisee : une seule couleur ne dit pas la meme chose
 * qu'un clignotement bleu).
 *
 * Pourquoi une LED du tout : la fenetre d'appairage ne dure que deux minutes et
 * ne se voit nulle part ailleurs que dans un journal serie. Sans signal
 * visuel, l'utilisateur appuie, ne voit rien, appuie encore, et conclut que le
 * boitier est mort (cas 28 des regles du point d'acces).
 */

/** Etats affichables. L'intensite est volontairement basse : une WS2812 a
 *  pleine puissance dans un salon, la nuit, est agressive. */
typedef enum {
    LED_ETEINTE = 0,
    LED_DEMARRAGE,   /* blanc, respiration : la carte s'initialise */
    LED_PORTAIL,     /* bleu, clignotement rapide : point d'acces ouvert */
    LED_CONNECTE,    /* vert, un eclat bref toutes les 10 s */
    LED_APPAIRAGE,   /* bleu, respiration lente */
    LED_SUCCES,      /* vert fixe, puis eteint au bout de 3 s */
    LED_REFUS,       /* rouge, trois eclats */
    LED_DEFAUT,      /* orange, respiration lente : quelque chose cloche */
} led_etat_t;

/** Initialise la broche et lance la tache d'animation. */
esp_err_t led_demarrer(void);

/** Change l'etat affiche. Sans effet si la LED n'a pas pu demarrer. */
void led_etat(led_etat_t etat);

/** Affiche un etat bref (vert, rouge), puis revient a `apres`.
 *
 *  Sert a confirmer un appairage sans effacer le bleu de la fenetre : on veut
 *  « c'est bon » ET « la fenetre est toujours ouverte », pas l'un ou l'autre. */
void led_etat_bref(led_etat_t bref, led_etat_t apres);
