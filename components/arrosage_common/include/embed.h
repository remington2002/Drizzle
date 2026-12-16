#pragma once

#include <stddef.h>
#include <stdint.h>

/**
 * Taille reelle d'un fichier embarque par EMBED_TXTFILES.
 *
 * EMBED_TXTFILES ajoute un octet NUL de terminaison. Le servir tel quel casse le
 * fichier cote client : une page HTML le tolere, un script NON -- le navigateur
 * refuse d'analyser le fichier, ne definit aucune fonction, et la page s'affiche
 * sans jamais repondre. Le symptome ne dit rien de la cause : 26 345 octets
 * servis pour 26 344 sur disque, et une interface muette.
 *
 * Vit ici, hors du serveur HTTP, pour une seule raison : etre testable sans
 * embarquer ESP-IDF. C'est une fonction pure de ses deux bornes.
 *
 * @param debut  premier octet du fichier embarque
 * @param fin    octet juste apres le dernier (symbole _end d'EMBED_TXTFILES)
 * @return taille utile, octets NUL de fin exclus
 */
size_t embed_taille(const uint8_t *debut, const uint8_t *fin);
