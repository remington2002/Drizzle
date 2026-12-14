#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

/** Tolerance sur l'horodatage, en secondes, dans les deux sens. */
#define AUTH_TIMESTAMP_TOLERANCE_S 30

/** Taille d'une clef derivee et d'un HMAC-SHA256, en octets. */
#define AUTH_KEY_LEN 32

/**
 * Derive la clef propre a un noeud a partir du secret maitre et de sa MAC.
 * Deux noeuds n'ont jamais la meme clef ; la meme paire donne toujours la meme.
 */
void auth_derive_key(const uint8_t *master_secret, size_t secret_len,
                     const uint8_t mac[6], uint8_t out_key[AUTH_KEY_LEN]);

/**
 * Signe un message. Sortie : 64 caracteres hexadecimaux minuscules + '\0'.
 * Le message signe est "payload|timestamp|counter".
 */
esp_err_t auth_sign(const uint8_t key[AUTH_KEY_LEN], const char *payload,
                    uint32_t timestamp, uint32_t counter,
                    char out_hex[65]);

/**
 * Verifie une signature.
 * - ESP_OK             : signature valide, horodatage et compteur acceptables
 * - ESP_ERR_INVALID_CRC: signature differente (message altere ou mauvaise clef)
 * - ESP_ERR_INVALID_STATE: horodatage hors fenetre, ou compteur deja vu (rejeu)
 * - ESP_ERR_INVALID_ARG : argument NULL
 *
 * @param last_counter dernier compteur accepte pour ce noeud (0 = aucun).
 *                     Un compteur <= last_counter est un rejeu.
 * @param now          heure courante (epoch). Passee en parametre pour que la
 *                     fonction reste pure et testable sans horloge systeme.
 */
esp_err_t auth_verify(const uint8_t key[AUTH_KEY_LEN], const char *payload,
                      uint32_t timestamp, uint32_t counter, const char *hex,
                      uint32_t last_counter, uint32_t now);

/** Compare deux hex de signature en temps constant. */
bool auth_hex_egal(const char *a, const char *b);
