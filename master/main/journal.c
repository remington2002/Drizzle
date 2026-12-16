#include "journal.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "esp_log.h"
#include "horloge.h"
#include "nvs.h"

static const char *TAG = "journal";

#define NVS_ESPACE "drizzle_journal"
#define NVS_CLE    "entrees"

/* Disposition en memoire : tete = index de la prochaine case a ecrire,
   nombre = entrees valides (0 a JOURNAL_ENTREES). Les deux tiennent dans un
   seul blob, donc une ecriture NVS est atomique du point de vue du journal. */
typedef struct {
    uint16_t tete;
    uint16_t nombre;
    journal_entree_t entrees[JOURNAL_ENTREES];
} stockage_t;

static stockage_t s_stockage;

esp_err_t journal_demarrer(void) {
    memset(&s_stockage, 0, sizeof s_stockage);

    nvs_handle_t h;
    if (nvs_open(NVS_ESPACE, NVS_READONLY, &h) != ESP_OK) {
        ESP_LOGI(TAG, "journal vide");
        return ESP_OK;
    }
    size_t taille = sizeof s_stockage;
    esp_err_t err = nvs_get_blob(h, NVS_CLE, &s_stockage, &taille);
    nvs_close(h);

    if (err != ESP_OK || taille != sizeof s_stockage || s_stockage.nombre > JOURNAL_ENTREES ||
        s_stockage.tete >= JOURNAL_ENTREES) {
        /* Blob absent, tronque ou d'une version precedente : on repart propre
           plutot que de lire des octets qui ne veulent plus rien dire. */
        memset(&s_stockage, 0, sizeof s_stockage);
        ESP_LOGW(TAG, "journal illisible : remis a zero");
        return ESP_OK;
    }

    ESP_LOGI(TAG, "%u entree(s) en memoire", (unsigned)s_stockage.nombre);
    return ESP_OK;
}

static void enregistrer(void) {
    nvs_handle_t h;
    if (nvs_open(NVS_ESPACE, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    nvs_set_blob(h, NVS_CLE, &s_stockage, sizeof s_stockage);
    nvs_commit(h);
    nvs_close(h);
}

void journal_noter(const char *format, ...) {
    if (format == NULL) {
        return;
    }

    journal_entree_t *e = &s_stockage.entrees[s_stockage.tete];

    /* L'heure n'est datee que si elle est fiable : une entree a 1970 serait
       pire qu'une entree sans date. */
    e->epoch_s = horloge_synchronisee() ? (horloge_epoch_ms() / 1000) : 0;

    va_list args;
    va_start(args, format);
    vsnprintf(e->texte, sizeof e->texte, format, args);
    va_end(args);

    s_stockage.tete = (uint16_t)((s_stockage.tete + 1) % JOURNAL_ENTREES);
    if (s_stockage.nombre < JOURNAL_ENTREES) {
        s_stockage.nombre++;
    }
    enregistrer();
}

size_t journal_lire(journal_entree_t *dest, size_t max) {
    if (dest == NULL || max == 0) {
        return 0;
    }
    size_t n = 0;
    /* De la plus recente a la plus ancienne : la derniere ecrite est juste
       avant la tete. */
    for (size_t i = 0; i < s_stockage.nombre && n < max; i++) {
        size_t idx = (s_stockage.tete + JOURNAL_ENTREES - 1 - i) % JOURNAL_ENTREES;
        dest[n++] = s_stockage.entrees[idx];
    }
    return n;
}
