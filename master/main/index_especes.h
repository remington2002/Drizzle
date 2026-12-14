#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

/*
 * Index d'especes en ligne, decoupe par lettre.
 *
 * Pourquoi pas le catalogue entier : l'arbre JSON complet occupe 17,5 Ko de
 * RAM pour 40 especes, donc 4,2 Mo pour 10 000, sur une puce qui en a 216 Ko
 * libres. Ici on ne tient qu'un seul morceau a la fois -- une seule lettre --
 * donc la consommation ne depend plus de la taille du catalogue.
 *
 * Le catalogue embarque dans le firmware (especes.c, en flash, zero RAM) reste
 * le repli hors ligne : les especes courantes sont toujours disponibles sans
 * reseau. L'index en ligne sert a aller au-dela.
 */

/* Une ligne d'index : ce qu'il faut pour afficher un resultat de recherche. */
typedef struct {
    uint16_t id;
    char nom[32];
    char libelle[48];
} index_resultat_t;

/** Remet le cache a zero. A appeler au demarrage. */
esp_err_t index_demarrer(void);

/**
 * Cherche dans l'index en ligne les especes dont le nom ou le libelle contient
 * `texte` (sans tenir compte de la casse).
 *
 * Bloquant : une requete HTTPS pour la lettre demandee, ensuite le morceau est
 * garde en cache. Retourne le nombre de resultats, 0 si rien -- y compris hors
 * ligne, sans que l'appelant ait a distinguer les deux cas.
 */
size_t index_chercher(const char *texte, index_resultat_t *dest, size_t max);

/**
 * Lit la fiche d'une espece absente du catalogue embarque : seuils, profil et
 * libelle. La fiche est liberee aussitot apres lecture.
 *
 * @return ESP_OK, ESP_ERR_NOT_FOUND (espece inconnue), ESP_FAIL (reseau)
 */
esp_err_t index_fiche(uint16_t id, uint16_t *seuil_arrosage, uint16_t *seuil_arret,
                      char *libelle, size_t taille_libelle,
                      char *profil, size_t taille_profil);

/**
 * Fiche brute d'une espece, telle qu'elle est publiee : l'interface recoit le
 * JSON du catalogue sans qu'on le reecrive, donc aucun champ ne se perd en
 * route.
 */
esp_err_t index_fiche_brute(uint16_t id, char *dest, size_t taille);

/**
 * Version et nombre d'especes du catalogue en ligne, lues dans un fichier de
 * quelques dizaines d'octets et gardees une heure en memoire. Rend false hors
 * ligne : l'appelant affiche alors ce qu'il sait, pas un chiffre invente.
 */
bool index_info(uint32_t *version, uint16_t *total);

/** Vrai si le dernier appel reseau a echoue (pour le dire a l'utilisateur). */
bool index_hors_ligne(void);

/** Oublie tout ce qui est en cache (morceaux et info). */
void index_invalider(void);

/**
 * Profil de secours, quand il n'y a ni reseau ni espece choisie : de quoi
 * configurer un pot sans jamais laisser l'utilisateur devant une liste vide.
 */
void index_secours(uint16_t *seuil_arrosage, uint16_t *seuil_arret,
                   char *libelle, size_t taille_libelle);
