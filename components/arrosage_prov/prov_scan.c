#include "prov.h"

#include <stdio.h>
#include <string.h>

/*
 * Serialisation de la liste des reseaux Wi-Fi trouves.
 *
 * Isolee du code Wi-Fi pour rester testable sur PC : le scan lui-meme ne peut
 * evidemment pas etre exerce hors cible.
 */

/* Table de correspondance chiffres -> caracteres JSON, pour eviter d'appeler
   snprintf sur chaque octet (le C6 a peu de tas et le scan peut remonter
   30 reseaux). */
static const char HEX[] = "0123456789abcdef";

/* Ecrit une chaine JSON echappee dans dest. Renvoie le nombre d'octets ecrits,
   ou -1 si la place manque. */
static int echapper(char *dest, size_t taille, const char *src) {
    size_t j = 0;
    for (size_t i = 0; src[i] != '\0'; i++) {
        unsigned char c = (unsigned char)src[i];
        const char *remp = NULL;
        char seq[7];
        size_t lremp = 0;

        if (c == '"') {
            remp = "\\\"";
            lremp = 2;
        } else if (c == '\\') {
            remp = "\\\\";
            lremp = 2;
        } else if (c == '\n') {
            remp = "\\n";
            lremp = 2;
        } else if (c == '\r') {
            remp = "\\r";
            lremp = 2;
        } else if (c == '\t') {
            remp = "\\t";
            lremp = 2;
        } else if (c < 0x20) {
            /* Caractere de controle : notation \u00XX */
            seq[0] = '\\';
            seq[1] = 'u';
            seq[2] = '0';
            seq[3] = '0';
            seq[4] = HEX[(c >> 4) & 0xF];
            seq[5] = HEX[c & 0xF];
            seq[6] = '\0';
            remp = seq;
            lremp = 6;
        } else {
            seq[0] = (char)c;
            seq[1] = '\0';
            remp = seq;
            lremp = 1;
        }

        if (j + lremp + 1 > taille) {
            return -1;
        }
        memcpy(dest + j, remp, lremp);
        j += lremp;
    }
    dest[j] = '\0';
    return (int)j;
}

int prov_scan_vers_json(const prov_reseau_t *liste, int n, char *sortie, size_t taille) {
    if (liste == NULL || sortie == NULL || taille == 0) {
        return -1;
    }
    if (n < 0) {
        n = 0;
    }

    size_t j = 0;
    int r = snprintf(sortie, taille, "{\"reseaux\":[");
    if (r < 0 || (size_t)r >= taille) {
        return -1;
    }
    j = (size_t)r;

    for (int i = 0; i < n; i++) {
        char nom[PROV_MAX_SSID * 6 + 1];
        /* Un SSID peut aussi contenir des octets > 0x7F : on les laisse tels
           quels, l'UTF-8 est valide en JSON. Seuls les caracteres de controle
           et les guillemets doivent etre echappes. */
        if (echapper(nom, sizeof(nom), liste[i].ssid) < 0) {
            continue;
        }

        r = snprintf(sortie + j, taille - j, "%s{\"s\":\"%s\",\"r\":%d,\"o\":%d}", i > 0 ? "," : "",
                     nom, (int)liste[i].rssi, liste[i].authmode != 0 ? 1 : 0);
        if (r < 0 || (size_t)r >= taille - j) {
            return -1;
        }
        j += (size_t)r;
    }

    r = snprintf(sortie + j, taille - j, "]}");
    if (r < 0 || (size_t)r >= taille - j) {
        return -1;
    }
    return (int)(j + (size_t)r);
}
