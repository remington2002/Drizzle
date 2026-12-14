#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

/*
 * Detection de mise a jour.
 *
 * Le maitre interroge GitHub toutes les heures et publie ce qu'il trouve en
 * retenu sur drizzle/maj/dispo. Les pots lisent ce topic a chaque reveil.
 *
 * L'objectif n'est PAS de flasher ici : c'est de savoir qu'une version existe,
 * et de le dire a l'utilisateur. Le firmware ne se met jamais a jour dans le
 * dos du client sans qu'il puisse au moins le constater.
 */

#define MAJ_TOPIC_AUTO   "drizzle/maj/dispo"
#define MAJ_INTERVALLE_MS (60 * 60 * 1000)   /* une heure, non reglable */

/** Resultat de la comparaison de deux versions "X.Y.Z". */
typedef enum {
    MAJ_EGALE = 0,
    MAJ_PLUS_RECENTE,    /* la version candidate est plus recente */
    MAJ_PLUS_ANCIENNE,   /* candidate plus ancienne : on refuse le downgrade */
    MAJ_INCOMPARABLE,    /* chaine illisible */
} maj_comparaison_t;

/**
 * Compare deux versions semantiques "1.2.3".
 *
 * Pure et testable sans reseau. Un nombre de composants different ne fait pas
 * echouer : "1.2" est lu comme "1.2.0".
 */
maj_comparaison_t maj_comparer(const char *actuelle, const char *candidate);

/**
 * Demarre la verification periodique des mises a jour.
 *
 * Lance une tache qui interroge GitHub toutes les heures. Sans Internet ou
 * sans reseau, la tache se contente de reessayer : le maitre reste utilisable.
 *
 * @param depot "owner/repo" du depot GitHub
 */
esp_err_t maj_demarrer(const char *depot);

/** Version la plus recente connue, ou NULL si jamais verifie. */
const char *maj_version_disponible(void);
