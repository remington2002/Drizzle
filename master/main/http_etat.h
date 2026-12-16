#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "config.h"
#include "decide.h"

/* Table des pots du maitre.
 *
 * Ce fichier existe pour sortir cet etat du serveur HTTP : il etait noye dans
 * mille cent lignes de handlers, alors que c'est lui que tout le reste lit et
 * ecrit. Le mettre a part ne le rend pas prive (voir la justification en tete de
 * http_etat.c) mais il lui donne un seul domicile.
 */

#define MAX_POTS 8

/* Etat d'un pot, tel qu'il est affiche dans l'interface. */
typedef struct {
    char nom[40];
    int humidite;        /* % instantane ou -1 si inconnu (affichage) */
    int humidite_lissee; /* moyenne 30 s : c'est elle qui DECIDE l'arrosage */
    int brut;            /* valeur ADC brute, instantanee */
    int brut_lisse;
    int64_t vu_ms;           /* date de la derniere mesure (monotone) */
    int64_t vu_epoch_ms;     /* idem, heure absolue ; 0 si non synchronisee */
    int64_t premiere_vue_ms; /* premier contact depuis le demarrage du maitre */
    bool arrosage;
    bool sonde_hs;      /* la sonde ne repond plus (fils, alimentation) */
    bool configure;     /* une espece a ete choisie pour ce pot */
    pot_config_t cfg;   /* seuils COPIES ici a la configuration */
    char etiquette[40]; /* nom lisible de l'espece, garde avec les seuils */
    action_t action;    /* ce que le maitre decide pour ce pot */
} pot_t;

extern pot_t etat_pots[MAX_POTS];
extern int etat_nb_pots;

/** Verrou protegeant la table. Tout acces en ecriture passe par lui. */
extern SemaphoreHandle_t etat_verrou;

/** Retrouve un pot par son nom, ou le cree (et restaure son espece s'il etait
 *  deja configure). NULL si la table est pleine. */
pot_t *etat_pot_ou_creer(const char *nom);

/** Action decidee pour un pot, selon ses seuils et le verrou d'arrosage. */
action_t action_pour(const pot_t *p);

/** Recalcule l'action de tous les pots. A appeler apres tout changement de
 *  consigne ou de verrou : un arret qui n'agirait qu'a la mesure suivante
 *  laisserait une pompe demarrer apres l'annonce de l'arret. */
void recalculer_actions(void);

/**
 * Etat du boitier (mises a jour + verrou d'arrosage) en JSON.
 *
 * Ecrit, sans accolade de document :
 *   "maj":{...},"arrosage":{"verrouille":...,"raison":"..."}
 *
 * Impose par l'experience : ces champs existaient dans deux reponses ecrites
 * separement, et c'est comme ca qu'une modification est partie dans la mauvaise.
 *
 * @return nombre d'octets ecrits (comme snprintf), 0 si ca ne tient pas
 */
int boitier_json(char *dest, size_t taille);
