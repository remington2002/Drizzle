#include <string.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

/* Verification du jeton d'acces de l'API web.
 *
 * Isolee de l'IDF pour rester testable sur PC : c'est la seule partie de la
 * securite du maître qui peut se verifier sans materiel.
 */

#define JETON_TAILLE  32

/* Comparaison a temps constant. Une comparaison naive s'arrete au premier
   caractere different, et le temps de reponse revele alors le jeton
   caractere par caractere. */
static bool egal_a_temps_constant(const char *a, const char *b, size_t n)
{
    unsigned char diff = 0;
    for (size_t i = 0; i < n; i++) {
        diff |= (unsigned char)(a[i] ^ b[i]);
    }
    return diff == 0;
}

bool jeton_valide(const char *entete_authorization, const char *jeton_attendu)
{
    if (entete_authorization == NULL || jeton_attendu == NULL) {
        return false;
    }

    /* L'en-tete doit etre "Bearer <jeton>". */
    static const char prefixe[] = "Bearer ";
    size_t len_prefixe = sizeof(prefixe) - 1;
    if (strncmp(entete_authorization, prefixe, len_prefixe) != 0) {
        return false;
    }

    const char *fourni = entete_authorization + len_prefixe;
    size_t len_fourni = strlen(fourni);
    size_t len_attendu = strlen(jeton_attendu);

    /* Longueurs differentes : on ne renvoie pas tout de suite, sinon la
       longueur du jeton fuite au premier essai. */
    if (len_fourni != len_attendu) {
        return false;
    }
    if (len_attendu == 0) {
        return false;
    }

    return egal_a_temps_constant(fourni, jeton_attendu, len_attendu);
}
