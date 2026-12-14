/* Faux NVS en memoire pour les tests host.
 * Permet de tester config_load_pot / config_save_pot sans flash ni ESP-IDF. */
#include <stdlib.h>
#include <string.h>
#include "nvs.h"

#define FAUX_MAX_ENTREES 8
#define FAUX_TAILLE_VAL  512

typedef struct {
    int utilise;
    char cle[32];
    unsigned char val[FAUX_TAILLE_VAL];
    size_t len;
} faux_entree;

static faux_entree g_store[FAUX_MAX_ENTREES];
static int g_ouvert = 0;

/* Utilise par les tests pour repartir d'un etat propre. */
void faux_nvs_reset(void)
{
    memset(g_store, 0, sizeof g_store);
    g_ouvert = 0;
}

esp_err_t nvs_open(const char *ns, int mode, nvs_handle_t *out)
{
    (void)ns;
    (void)mode;
    g_ouvert = 1;
    if (out) *out = 1;
    return ESP_OK;
}

void nvs_close(nvs_handle_t h) { (void)h; g_ouvert = 0; }

static faux_entree *trouver(const char *cle)
{
    for (int i = 0; i < FAUX_MAX_ENTREES; i++) {
        if (g_store[i].utilise && strcmp(g_store[i].cle, cle) == 0) {
            return &g_store[i];
        }
    }
    return NULL;
}

esp_err_t nvs_get_blob(nvs_handle_t h, const char *cle, void *out, size_t *len)
{
    (void)h;
    if (!cle || !len) return ESP_ERR_INVALID_ARG;
    faux_entree *e = trouver(cle);
    if (!e) return ESP_ERR_NOT_FOUND;
    if (!out) { *len = e->len; return ESP_OK; }
    if (*len < e->len) return ESP_ERR_INVALID_SIZE;
    memcpy(out, e->val, e->len);
    *len = e->len;
    return ESP_OK;
}

esp_err_t nvs_set_blob(nvs_handle_t h, const char *cle, const void *in, size_t len)
{
    (void)h;
    if (!cle || !in || len > FAUX_TAILLE_VAL) return ESP_ERR_INVALID_ARG;
    faux_entree *e = trouver(cle);
    if (!e) {
        for (int i = 0; i < FAUX_MAX_ENTREES; i++) {
            if (!g_store[i].utilise) { e = &g_store[i]; break; }
        }
    }
    if (!e) return ESP_ERR_NO_MEM;
    e->utilise = 1;
    strncpy(e->cle, cle, sizeof e->cle - 1);
    memcpy(e->val, in, len);
    e->len = len;
    return ESP_OK;
}

esp_err_t nvs_commit(nvs_handle_t h) { (void)h; return ESP_OK; }
