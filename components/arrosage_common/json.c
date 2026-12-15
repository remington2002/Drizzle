/* Echappement de chaine JSON, commun au maitre et aux outils.
 *
 * Pourquoi ce fichier existe : toutes les chaines du firmware etaient
 * interpolees telles quelles dans les reponses. Tant que le contenu vient du
 * firmware lui-meme, ca passe. Le jour ou un nom d'espece du catalogue, une
 * etiquette rangee en NVS ou une ligne de journal contient un guillemet, la
 * reponse devient invalide -- et ce n'est pas l'appel qui casse, c'est toute
 * la page, parce que JSON.parse refuse le document entier.
 *
 * Une troncature reste possible quand le tampon est trop petit : c'est
 * volontaire. Une valeur coupee s'affiche mal, un document invalide ne
 * s'affiche pas du tout.
 */
#include "json.h"

#include <stdio.h>

size_t json_echapper(const char *src, char *dest, size_t taille)
{
    if (dest == NULL || taille == 0) {
        return 0;
    }
    if (src == NULL) {
        dest[0] = '\0';
        return 0;
    }

    size_t ecrit = 0;
    for (const unsigned char *p = (const unsigned char *)src; *p != '\0'; p++) {
        char morceau[8];
        size_t longueur = 0;

        switch (*p) {
        case '"':
            morceau[0] = '\\';
            morceau[1] = '"';
            longueur = 2;
            break;
        case '\\':
            morceau[0] = '\\';
            morceau[1] = '\\';
            longueur = 2;
            break;
        case '\n':
            morceau[0] = '\\';
            morceau[1] = 'n';
            longueur = 2;
            break;
        case '\r':
            morceau[0] = '\\';
            morceau[1] = 'r';
            longueur = 2;
            break;
        case '\t':
            morceau[0] = '\\';
            morceau[1] = 't';
            longueur = 2;
            break;
        default:
            if (*p < 0x20) {
                /* Les caracteres de commande n'ont pas de raccourci : JSON
                   impose la forme \u00XX (toujours quatre chiffres). */
                snprintf(morceau, sizeof(morceau), "\\u%04x", (unsigned)*p);
                longueur = 6;
            } else {
                morceau[0] = (char)*p;
                longueur = 1;
            }
            break;
        }

        /* On refuse d'ecrire une sequence entamee : mieux vaut une chaine plus
           courte qu'une sequence \u00 coupee au milieu. */
        if (ecrit + longueur + 1 > taille) {
            break;
        }
        for (size_t i = 0; i < longueur; i++) {
            dest[ecrit + i] = morceau[i];
        }
        ecrit += longueur;
    }

    dest[ecrit] = '\0';
    return ecrit;
}
