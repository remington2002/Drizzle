#include "prov.h"

#include <string.h>
#include <stdbool.h>

/*
 * Validation des identifiants Wi-Fi saisis par l'utilisateur.
 *
 * Isolee dans son propre fichier, sans dependance ESP-IDF, pour rester
 * testable sur PC : c'est la seule partie du provisioning qui contient de la
 * logique, le reste est de la plomberie Wi-Fi.
 */

esp_err_t prov_valider(const char *ssid, const char *pass)
{
    if (ssid == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    size_t ls = strlen(ssid);
    if (ls == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    /* La spec 802.11 plafonne le SSID a 32 octets et la cle WPA2 a 63
       caracteres. Refuser ici evite d'enregistrer une config que le driver
       rejettera plus tard, sans explication pour l'utilisateur. */
    if (ls > PROV_MAX_SSID) {
        return ESP_ERR_INVALID_SIZE;
    }
    if (pass != NULL) {
        size_t lp = strlen(pass);
        if (lp > PROV_MAX_PASS - 1) {
            return ESP_ERR_INVALID_SIZE;
        }
        /* Un mot de passe WPA2 doit faire au moins 8 caracteres, ou etre vide
           (reseau ouvert). Entre 1 et 7, c'est une faute de frappe. */
        if (lp > 0 && lp < 8) {
            return ESP_ERR_INVALID_ARG;
        }
    }
    return ESP_OK;
}

