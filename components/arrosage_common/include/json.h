#pragma once

#include <stddef.h>

/** Copie `src` dans `dest` en echappant ce qui casserait une chaine JSON :
 *  guillemet, antislash, sauts de ligne, caracteres de commande.
 *
 *  `dest` recoit TOUJOURS une chaine terminee par NUL (des lors que taille
 *  n'est pas nulle), quitte a etre tronquee, et jamais une sequence
 *  d'echappement entamee.
 *
 *  @param src    chaine source (NULL traite comme vide)
 *  @param dest   tampon de sortie
 *  @param taille taille totale du tampon, NUL final compris
 *  @return nombre d'octets ecrits, hors NUL final
 */
size_t json_echapper(const char *src, char *dest, size_t taille);
