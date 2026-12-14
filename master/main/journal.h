#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

/*
 * Journal du maitre : ce qui s'est passe, dans l'ordre, en texte lisible.
 *
 * Pourquoi : le critere de reussite du projet est « 3 pots vivent 3 mois sans
 * intervention ». Quand quelque chose deraille au bout de trois semaines, la
 * seule question utile est « qu'est-ce qui s'est passe avant ? ». Les journaux
 * serie disparaissent au redemarrage ; ici, les dernieres lignes survivent a
 * une coupure de courant.
 *
 * Volontairement pauvre : une date, une phrase. Pas de niveaux, pas de
 * categories, pas de rotation. Un journal qu'on ne lit pas est un journal
 * inutile -- il doit tenir sur un telephone en une page.
 */

/* 32 entrees de 80 octets = 2,5 Ko : assez pour plusieurs jours d'evenements
   reels (appairage, changement d'espece, catalogue, coupures), et assez petit
   pour qu'une ecriture NVS reste instantanee. 72 octets de texte : a 56, la
   ligne « espece cactus (arrosage <8%, arret >25%) » etait coupee au milieu
   du dernier seuil. */
#define JOURNAL_ENTREES 32
#define JOURNAL_TEXTE 72

typedef struct {
    int64_t epoch_s;                  /* 0 si l'heure n'etait pas fiable */
    char texte[JOURNAL_TEXTE];
} journal_entree_t;

/** Charge le journal depuis la NVS. A appeler au demarrage. */
esp_err_t journal_demarrer(void);

/**
 * Ajoute une entree (printf-like). Les plus anciennes sortent.
 *
 * Ecrit la NVS a chaque appel : a reserver aux evenements rares. Un pot qui
 * bavarde ne doit pas user la flash -- c'est pour ca que les mesures ne sont
 * pas journalisees.
 */
void journal_noter(const char *format, ...) __attribute__((format(printf, 1, 2)));

/**
 * Copie les entrees, de la plus recente a la plus ancienne.
 *
 * @return nombre d'entrees copiees
 */
size_t journal_lire(journal_entree_t *dest, size_t max);
