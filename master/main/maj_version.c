#include <string.h>
#include <stdlib.h>
#include "maj.h"

/* Comparaison de versions, isolee de l'IDF pour rester testable sur PC.
   C'est la seule partie de la detection de mise a jour qui peut se verifier
   sans reseau ni materiel. */

static long lire_composant(const char **p) {
    const char *s = *p;
    if (*s == '\0' || *s == '.' || *s == '-') {
        return -1;
    }
    char *fin = NULL;
    long v = strtol(s, &fin, 10);
    if (fin == s) {
        return -1;
    }
    /* Un suffixe "-rc1" se compare comme sa version de base : on ne pousse
       pas une pre-release a un client. */
    *p = fin;
    return v;
}

maj_comparaison_t maj_comparer(const char *actuelle, const char *candidate) {
    if (actuelle == NULL || candidate == NULL) {
        return MAJ_INCOMPARABLE;
    }
    if (*actuelle == 'v' || *actuelle == 'V')
        actuelle++;
    if (*candidate == 'v' || *candidate == 'V')
        candidate++;

    for (int i = 0; i < 3; i++) {
        long a = lire_composant(&actuelle);
        long c = lire_composant(&candidate);

        /* "1.2" vaut "1.2.0" : un composant manquant vaut zero. */
        if (a < 0 && c < 0) {
            return MAJ_EGALE;
        }
        if (a < 0)
            a = 0;
        if (c < 0)
            c = 0;

        if (c > a)
            return MAJ_PLUS_RECENTE;
        if (c < a)
            return MAJ_PLUS_ANCIENNE;

        if (*actuelle == '.')
            actuelle++;
        if (*candidate == '.')
            candidate++;
    }
    return MAJ_EGALE;
}
