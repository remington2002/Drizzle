#include "embed.h"

size_t embed_taille(const uint8_t *debut, const uint8_t *fin) {
    if (debut == NULL || fin == NULL || fin < debut) {
        return 0;
    }
    size_t taille = (size_t)(fin - debut);
    while (taille > 0 && debut[taille - 1] == 0) {
        taille--;
    }
    return taille;
}
