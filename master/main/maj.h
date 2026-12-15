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
/* Plus d'intervalle fixe : la verification se programme par jours coches et
   heure locale (voir reglages.h). */

/** Prefixe de l'URL GitHub utilisee par le maitre (pour l'afficher). */
#define MAJ_DEPOT_AFFICHE "remington2002/Drizzle"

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
/** Ce que GitHub publie, que ce soit plus recent ou non ("" si aucune release). */
const char *maj_version_distante(void);

/** Version plus recente a installer, ou NULL. */
const char *maj_version_disponible(void);

/**
 * Secondes ecoulees depuis la derniere verification reussie, -1 si aucune.
 *
 * L'interface affiche « verifie il y a 12 min » plutot qu'un « a jour » qui ne
 * prouve rien : sans horodatage, impossible de distinguer « rien a signaler »
 * de « la tache est morte ».
 */
int64_t maj_derniere_verification_s(void);

/** Demande une verification immediate, sans attendre l'heure suivante. */
void maj_verifier_maintenant(void);

/**
 * Verrou d'arrosage : a poser des le declenchement d'une mise a jour.
 *
 * Regle non negociable du projet : aucune pompe ne doit tourner pendant qu'une
 * flash s'ecrit. Le noeud redemarre au milieu du cycle, la pompe reste
 * alimentee et le sol est noye sans que personne ne le voie. Le verrou est
 * volontairement dans le maitre : un seul endroit decide, et l'interface peut
 * dire pourquoi l'arrosage est suspendu.
 *
 * @param verrouille true pour suspendre, false pour rendre l'arrosage
 * @param raison courte phrase affichee a l'utilisateur (peut etre NULL)
 */
void maj_verrouiller_arrosage(bool verrouille, const char *raison);

/** Vrai si l'arrosage est suspendu par une mise a jour en cours. */
bool maj_arrosage_verrouille(void);

/** Pourquoi il est suspendu, ou "" (jamais NULL). */
const char *maj_verrou_raison(void);

/*
 * Installation de la mise a jour.
 *
 * Le maître savait qu'une version existait ; il sait maintenant la prendre.
 * L'URL du binaire est CONSTRUITE a partir du tag, jamais lue dans le JSON de
 * la release : la convention de nom (`drizzle-maitre-<version>.bin`) est tenue
 * par tools/publier_release.py, et la lire demanderait de garder toute la
 * reponse alors qu'on n'en garde que 2 Ko.
 *
 * L'installation est bloquante et longue (1,2 Mo par HTTPS). Elle tourne dans
 * sa propre tache : une requete HTTP ne doit pas attendre la fin du flash.
 */

/**
 * Lance l'installation de la version disponible.
 *
 * Pose le verrou d'arrosage AVANT de telecharger quoi que ce soit : on ne
 * suspend pas une pompe apres avoir commence a ecrire la flash.
 *
 * @return ESP_OK si la tache est lancee, ESP_ERR_INVALID_STATE si aucune
 *         version n'est disponible ou si une installation tourne deja.
 */
esp_err_t maj_installer_demarrer(void);

/** Vrai pendant le telechargement et l'ecriture de la flash. */
bool maj_installation_en_cours(void);

/** Derniere erreur d'installation, ou "" (remise a zero a chaque essai). */
const char *maj_erreur_installation(void);
