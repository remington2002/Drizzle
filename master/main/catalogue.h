#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

/**
 * Catalogue d'especes telecharge depuis GitHub et garde en flash.
 *
 * POURQUOI PAS DANS LE BINAIRE :
 * - corriger un seuil ne doit pas demander de reflasher tous les pots ;
 * - ajouter une plante ne doit pas demander une release OTA ;
 * - le maître n'a pas besoin de garder les fiches en RAM, seulement le
 *   texte pour la recherche et l'affichage du pot courant.
 *
 * MODE DEGRADE OBLIGATOIRE : sans Internet, on garde la copie en flash. Sans
 * flash, le catalogue compile en secours prend le relais. Un menu vide est
 * un echec produit : le client ne peut plus rien choisir.
 */

/** Resultat d'une recherche dans le catalogue. */
typedef struct {
    const char *nom;      /* cle stable, envoyee a POST /api/espece */
    const char *libelle;  /* texte affiche */
    const char *profil;   /* besoin en eau, affiche */
    uint8_t     id;
} espece_resultat_t;

/**
 * Fiche complete d'une espece.
 *
 * Les champs de presentation (famille, categorie, rusticite, sol, feuillage,
 * floraison, origine, description, source) sont OPTIONNELS : un catalogue qui
 * ne les fournit pas reste valide, et l'interface n'affiche que ce qu'elle a.
 * C'est deliberé : on ne veut pas inventer une rusticite pour remplir une
 * case vide.
 *
 * `source` est l'URL de la fiche d'origine quand les donnees viennent d'un
 * site exterieur : l'attribution n'est pas optionnelle.
 */
typedef struct {
    uint8_t     id;
    const char *nom;
    const char *libelle;
    const char *profil;      /* besoin en eau */
    const char *lumiere;     /* exposition */
    const char *conseil;
    const char *famille;
    const char *categorie;   /* type botanique : vivace, succulente... */
    const char *rusticite;
    const char *sol;
    const char *feuillage;
    const char *floraison;
    const char *fleurs;
    const char *origine;
    const char *description;
    const char *source;
    uint16_t    seuil_arrosage;
    uint16_t    seuil_arret;
    bool        craint_sur_arrosage;
} espece_fiche_t;

/** Fiche complete, ou NULL si l'identifiant est inconnu.
 *
 *  Les chaines appartiennent au catalogue : elles restent valides tant que le
 *  catalogue n'est pas remplace. L'appelant ne les libere jamais. */
const espece_fiche_t *catalogue_fiche_ptr(uint8_t id);

/** Charge le catalogue : tente le rafraichissement depuis GitHub, retombe
 *  sur la copie en flash, puis sur la table compilee. Jamais d'echec qui
 *  laisserait le catalogue vide.
 *  Bloque quelques secondes au demarrage : a appeler APRES le Wi-Fi, dans une
 *  tache a part pour ne pas retarder l'interface. */
esp_err_t catalogue_demarrer(void);

/**
 * Vrai si la copie telechargee est absente, illisible ou datee de plus de 24 h.
 *
 * Sert a declencher le telechargement A LA DEMANDE : le catalogue ne doit pas
 * partir en chasse sur Internet a chaque demarrage, seulement quand quelqu'un
 * cherche une espece -- c'est-a-dire quand il veut ajouter ou changer une
 * plante.
 */
bool catalogue_perime(void);

/** Rafraichit depuis GitHub. Non bloquant pour l'appelant s'il est deja en
 *  cours. Retourne ESP_ERR_INVALID_STATE si un rafraichissement est en cours. */
esp_err_t catalogue_rafraichir(void);

/** Nombre d'especes disponibles. */
uint16_t catalogue_nombre(void);

/** Recherche par sous-chaine, insensible a la casse, sur le nom et le libelle.
 *  Remplit `resultats` avec au plus `max` entrees et renvoie le nombre ecrit.
 *  Une recherche vide renvoie les premieres especes (liste d'accueil). */
uint16_t catalogue_chercher(const char *texte, espece_resultat_t *resultats,
                            uint16_t max);

/** Lit la fiche complete d'une espece par son id.
 *  ESP_ERR_NOT_FOUND si l'id n'existe pas dans le catalogue actif. */
esp_err_t catalogue_fiche(uint8_t id, const char **nom, const char **libelle,
                          const char **profil, const char **lumiere,
                          uint16_t *seuil_arrosage, uint16_t *seuil_arret,
                          bool *craint_sur_arrosage, const char **conseil);

/** Retrouve un id par son nom stable. */
bool catalogue_trouver(const char *nom, uint8_t *id);

/** Version du catalogue actif (celle du JSON charge). */
uint32_t catalogue_version(void);

/** D'ou vient le catalogue actif, pour l'afficher dans l'interface. */
const char *catalogue_origine(void);
