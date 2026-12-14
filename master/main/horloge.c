#include "horloge.h"

#include <time.h>
#include <sys/time.h>

#include "esp_log.h"
#include "esp_sntp.h"

static const char *TAG = "horloge";

static volatile bool s_synchro = false;

static void cb_synchro(struct timeval *tv)
{
    (void)tv;
    s_synchro = true;
    time_t maintenant = time(NULL);
    struct tm t;
    localtime_r(&maintenant, &t);
    ESP_LOGI(TAG, "heure synchronisee : %04d-%02d-%02d %02d:%02d:%02d",
             t.tm_year + 1900, t.tm_mon + 1, t.tm_mday,
             t.tm_hour, t.tm_min, t.tm_sec);
}

esp_err_t horloge_demarrer(void)
{
    /* Sans TZ, localtime() rend de l'UTC : le journal afficherait 15 h quand
       il est 16 h, et l'utilisateur croirait a une panne d'horloge. Le v1 est
       francais ; un kit vendu ailleurs demandera un fuseau en reglage. */
    setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1);
    tzset();

    /* Un boitier qui redemarre apres une coupure repart de 1970 : il faut soit
       le reseau, soit un RTC sauvegarde. Sans heure, un horodatage n'a aucune
       valeur -- on prefere ne rien afficher plutot qu'une date fausse. */
    time_t maintenant = time(NULL);
    if (maintenant > 1700000000) {   /* novembre 2023 : heure plausible */
        s_synchro = true;
        return ESP_OK;
    }

    esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
    esp_sntp_setservername(0, "pool.ntp.org");
    esp_sntp_set_time_sync_notification_cb(cb_synchro);
    esp_sntp_init();
    ESP_LOGI(TAG, "attente de l'heure reseau (pool.ntp.org)");
    return ESP_OK;
}

bool horloge_synchronisee(void)
{
    return s_synchro;
}

int64_t horloge_epoch_ms(void)
{
    if (!s_synchro) {
        return 0;
    }
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (int64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000;
}
