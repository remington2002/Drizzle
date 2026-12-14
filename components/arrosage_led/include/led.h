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
    LED_SOIF,        /* orange, respiration : un pot est sous son seuil */
    LED_TROP_HUMIDE, /* rouge, respiration : plante qui craint l'exces d'eau */
    LED_ARROSAGE,    /* cyan, respiration : une pompe tourne */
    LED_POT_MUET,    /* orange, deux eclats toutes les 5 s : pot muet */
    LED_APPAIRAGE,   /* bleu, respiration lente */
    LED_SUCCES,      /* vert fixe, puis eteint au bout de 3 s */
    LED_REFUS,       /* rouge, trois eclats */
    LED_DEFAUT,      /* orange, respiration lente : quelque chose cloche */
} led_etat_t;

/** Initialise la broche et lance la tache d'animation. */
esp_err_t led_demarrer(void);

/** Change l'etat affiche. Sans effet si la LED n'a pas pu demarrer. */
/**
 * Etat de CONNEXION : il prend la main sur l'etat des pots tant qu'il dure
 * (demarrage, portail, fenetre d'appairage, confirmation, refus).
 * LED_CONNECTE rend la main : la LED repasse alors a ce que disent les pots.
 */
void led_etat(led_etat_t etat);

/**
 * Etat des POTS : arrosage, soif, exces d'eau, pot muet.
 *
 * Il n'est applique que si aucun etat de connexion n'est en cours -- une
 * fenetre d'appairage ouverte ne doit pas etre masquee par un pot assoiffe,
 * sinon l'utilisateur ne sait pas qu'il peut appairer.
 */
void led_pots(led_etat_t etat);

/** Affiche un etat bref (vert, rouge), puis revient a `apres`.
 *
 *  Sert a confirmer un appairage sans effacer le bleu de la fenetre : on veut
 *  « c'est bon » ET « la fenetre est toujours ouverte », pas l'un ou l'autre. */
void led_etat_bref(led_etat_t bref, led_etat_t apres);
