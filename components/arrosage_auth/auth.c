#include "auth.h"

#include <string.h>
#include <stdio.h>
#include "mbedtls/md.h"
#include "esp_log.h"

static const char *TAG = "auth";

/* Marqueur de derivation, evite qu'une clef de signature serve ailleurs. */
static const char *DERIVATION_LABEL = "arrosage-node-key-v1";

void auth_derive_key(const uint8_t *master_secret, size_t secret_len,
                     const uint8_t mac[6], uint8_t out_key[AUTH_KEY_LEN])
{
    if (out_key == NULL) {
        return;
    }
    if (master_secret == NULL || secret_len == 0 || mac == NULL) {
        memset(out_key, 0, AUTH_KEY_LEN);
        return;
    }

    /* message = LABEL || 0x00 || mac[6] */
    uint8_t msg[64];
    size_t label_len = strlen(DERIVATION_LABEL);
    if (label_len + 1 + 6 > sizeof msg) {
        memset(out_key, 0, AUTH_KEY_LEN);
        return;
    }
    memcpy(msg, DERIVATION_LABEL, label_len);
    msg[label_len] = 0x00;
    memcpy(msg + label_len + 1, mac, 6);
    size_t msg_len = label_len + 1 + 6;

    if (mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256),
                        master_secret, secret_len,
                        msg, msg_len, out_key) != 0) {
        ESP_LOGE(TAG, "HMAC de derivation en echec");
        memset(out_key, 0, AUTH_KEY_LEN);
    }
}

/* Construit "payload|timestamp|counter" dans buf. */
static int construire_message(const char *payload, uint32_t timestamp,
                              uint32_t counter, char *buf, size_t buf_len)
{
    int n = snprintf(buf, buf_len, "%s|%lu|%lu",
                     payload, (unsigned long)timestamp, (unsigned long)counter);
    if (n < 0 || (size_t)n >= buf_len) {
        return -1;
    }
    return n;
}

esp_err_t auth_sign(const uint8_t key[AUTH_KEY_LEN], const char *payload,
                    uint32_t timestamp, uint32_t counter,
                    char out_hex[65])
{
    if (key == NULL || payload == NULL || out_hex == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    char msg[512];
    int n = construire_message(payload, timestamp, counter, msg, sizeof msg);
    if (n < 0) {
        return ESP_ERR_INVALID_SIZE;
    }

    uint8_t hmac[32];
    int r = mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256),
                            key, AUTH_KEY_LEN, (const uint8_t *)msg, (size_t)n,
                            hmac);
    if (r != 0) {
        return ESP_FAIL;
    }

    static const char *hexd = "0123456789abcdef";
    for (int i = 0; i < 32; i++) {
        out_hex[i * 2]     = hexd[(hmac[i] >> 4) & 0x0F];
        out_hex[i * 2 + 1] = hexd[hmac[i] & 0x0F];
    }
    out_hex[64] = '\0';
    return ESP_OK;
}

bool auth_hex_egal(const char *a, const char *b)
{
    if (a == NULL || b == NULL) {
        return false;
    }
    size_t la = strlen(a), lb = strlen(b);
    if (la != lb) {
        return false;
    }
    /* Comparaison a temps constant : ne pas sortir au premier octet different */
    unsigned char diff = 0;
    for (size_t i = 0; i < la; i++) {
        diff |= (unsigned char)(a[i] ^ b[i]);
    }
    return diff == 0;
}

esp_err_t auth_verify(const uint8_t key[AUTH_KEY_LEN], const char *payload,
                      uint32_t timestamp, uint32_t counter, const char *hex,
                      uint32_t last_counter, uint32_t now)
{
    if (key == NULL || payload == NULL || hex == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    /* Le hex attendu doit faire exactement 64 caracteres */
    if (strlen(hex) != 64) {
        return ESP_ERR_INVALID_CRC;
    }

    /* 1. Recalculer et comparer la signature AVANT de regarder le temps :
       une signature invalide ne doit pas renseigner sur la validite du reste. */
    char attendu[65];
    esp_err_t err = auth_sign(key, payload, timestamp, counter, attendu);
    if (err != ESP_OK) {
        return err;
    }
    if (!auth_hex_egal(attendu, hex)) {
        return ESP_ERR_INVALID_CRC;
    }

    /* 2. Anti-rejeu par compteur : strictement croissant */
    if (last_counter != 0 && counter <= last_counter) {
        ESP_LOGW(TAG, "rejeu detecte : compteur %lu <= %lu",
                 (unsigned long)counter, (unsigned long)last_counter);
        return ESP_ERR_INVALID_STATE;
    }

    /* 3. Anti-rejeu par horodatage : fenetre glissante des deux cotes.
       Le futur est tolere court : deux noeuds n'ont pas la meme derive d'horloge. */
    uint32_t delta = (timestamp > now) ? (timestamp - now) : (now - timestamp);
    if (delta > AUTH_TIMESTAMP_TOLERANCE_S) {
        ESP_LOGW(TAG, "horodatage hors fenetre : delta %lu s",
                 (unsigned long)delta);
        return ESP_ERR_INVALID_STATE;
    }

    return ESP_OK;
}
