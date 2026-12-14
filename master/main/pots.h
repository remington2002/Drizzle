#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "config.h"
#include "esp_err.h"

/**
 * Configuration de chaque pot, gardee en NVS par le maitre.
 *
 * POURQUOI CE MODULE
 * Un pot n'est pas joignable quand l'utilisateur choisit son espece : c'est le
 * maitre qui decide, et il doit donc savoir, apres une coupure de courant,
 * quelle plante pousse dans quel pot et avec quels seuils.
 *
 * POURQUOI LES SEUILS ET PAS SEULEMENT L'ID
 * Le catalogue est telecharge a la demande et purge au bout de 24 h. Si un pot
 * ne retenait que son identifiant d'espece, une purge ou une mise a jour du
 * catalogue changerait silencieusement les seuils d'une plante deja installee
 * -- voire les ferait disparaitre, et le pot n'arroserait plus du tout.
 * Le pot retient donc les seuils eux-memes : l'arrosage ne depend plus d'aucun
 * fichier telechargeable.
 */

/** Charge la liste depuis la NVS. A appeler au demarrage du maitre. */
esp_err_t pots_demarrer(void);

/**
 * Enregistre (ou remplace) la configuration d'un pot.
 *
 * `etiquette` est le nom lisible de l'espece ("Basilic"). Il est garde AVEC
 * les seuils : apres une purge du catalogue, le pot doit continuer d'afficher
 * quelle plante il porte, sinon l'utilisateur voit un pot configure sans
 * savoir avec quoi.
 */
esp_err_t pots_enregistrer(const char *nom, const pot_config_t *cfg,
                           const char *etiquette);

/** Etiquette enregistree pour un pot. false s'il n'y en a pas. */
bool pots_etiquette(const char *nom, char *out, size_t taille);

/** Lit la configuration d'un pot. false si ce pot n'a jamais ete configure. */
bool pots_lire(const char *nom, pot_config_t *out);

/** Nombre de pots enregistres. */
int pots_nombre(void);

/** Nom du pot enregistre a l'indice i, NULL si hors bornes. */
const char *pots_nom(int i);

/** Configuration du pot a l'indice i, NULL si hors bornes. */
const pot_config_t *pots_config(int i);
