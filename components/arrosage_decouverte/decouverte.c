#include "decouverte.h"

#include <string.h>

#include "arpa/inet.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/inet.h"
#include "lwip/sockets.h"
#include "nvs.h"

static const char *TAG = "decouverte";

#define NVS_ESPACE     "drizzle_net"
#define NVS_CLE_MAITRE "maitre"

/* Attente d'une reponse a une sonde directe : un maitre present repond en
   quelques millisecondes, inutile d'attendre plus longtemps. */
#define ATTENTE_DIRECTE_MS 400
/* Attente d'une reponse a une sonde en diffusion, plus longue : la trame doit
   traverser le point d'acces et revenir. */
#define ATTENTE_DIFFUSION_MS 1500

static volatile bool s_serveur_lance = false;

/* ------------------------------------------------------------------ */
/* Cote maitre : repondre aux pots qui cherchent                       */
/* ------------------------------------------------------------------ */

static void tache_servir(void *arg) {
    (void)arg;

    int s = socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
    if (s < 0) {
        ESP_LOGE(TAG, "socket UDP impossible : %d", errno);
        vTaskDelete(NULL);
        return;
    }

    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(DECOUV_PORTE);
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(s, (struct sockaddr *)&a, sizeof a) < 0) {
        ESP_LOGE(TAG, "port %d indisponible : %d", DECOUV_PORTE, errno);
        close(s);
        vTaskDelete(NULL);
        return;
    }

    ESP_LOGI(TAG, "les pots peuvent me trouver sur UDP %d", DECOUV_PORTE);

    char tampon[64];
    const char reponse[] = DECOUV_MAGIC " maitre";
    /* Plafond de reponses : empeche un appareil du reseau de faire de ce
       boitier un amplificateur de diffusion. Cinq reponses par seconde
       suffisent a tous les pots d'une maison. */
    int64_t fenetre_debut = 0;
    int reponses = 0;

    for (;;) {
        struct sockaddr_in source;
        socklen_t sl = sizeof source;
        int n = recvfrom(s, tampon, sizeof tampon - 1, 0, (struct sockaddr *)&source, &sl);
        if (n <= 0) {
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        tampon[n] = 0;
        if (strncmp(tampon, DECOUV_MAGIC, strlen(DECOUV_MAGIC)) != 0) {
            continue;
        }

        int64_t maintenant = esp_timer_get_time() / 1000;
        if (maintenant - fenetre_debut > 1000) {
            fenetre_debut = maintenant;
            reponses = 0;
        }
        if (reponses >= 5) {
            ESP_LOGW(TAG, "trop de sondes, reponse ignoree");
            continue;
        }
        reponses++;

        /* La reponse ne contient aucune adresse : le pot lit celle de
           l'expediteur, qui est forcement la bonne. */
        sendto(s, reponse, sizeof reponse - 1, 0, (struct sockaddr *)&source, sl);
        ESP_LOGI(TAG, "sonde de %s : repondu", inet_ntoa(source.sin_addr));
    }
}

esp_err_t decouverte_servir(void) {
    if (s_serveur_lance) {
        return ESP_OK;
    }
    s_serveur_lance = true;
    if (xTaskCreate(tache_servir, "decouverte", 3072, NULL, 2, NULL) != pdPASS) {
        s_serveur_lance = false;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

/* ------------------------------------------------------------------ */
/* Cote noeud : trouver le maitre                                      */
/* ------------------------------------------------------------------ */

static bool lire_memoire(char *hote, size_t taille) {
    nvs_handle_t h;
    if (nvs_open(NVS_ESPACE, NVS_READONLY, &h) != ESP_OK) {
        return false;
    }
    size_t n = taille;
    esp_err_t err = nvs_get_str(h, NVS_CLE_MAITRE, hote, &n);
    nvs_close(h);
    if (err != ESP_OK || n < 8) {
        return false;
    }
    return true;
}

static void ecrire_memoire(const char *hote) {
    nvs_handle_t h;
    if (nvs_open(NVS_ESPACE, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    nvs_set_str(h, NVS_CLE_MAITRE, hote);
    nvs_commit(h);
    nvs_close(h);
}

void decouverte_oublier(void) {
    nvs_handle_t h;
    if (nvs_open(NVS_ESPACE, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    nvs_erase_key(h, NVS_CLE_MAITRE);
    nvs_commit(h);
    nvs_close(h);
}

/* Envoie une sonde et attend la reponse. `vers` NULL = diffusion. */
static bool sonder(int s, const char *vers, int attente_ms, char *hote, size_t taille) {
    struct sockaddr_in d;
    memset(&d, 0, sizeof d);
    d.sin_family = AF_INET;
    d.sin_port = htons(DECOUV_PORTE);
    if (vers != NULL) {
        if (inet_pton(AF_INET, vers, &d.sin_addr) != 1) {
            return false;
        }
    } else {
        d.sin_addr.s_addr = htonl(INADDR_BROADCAST);
    }

    const char sonde[] = DECOUV_MAGIC " qui";
    if (sendto(s, sonde, sizeof sonde - 1, 0, (struct sockaddr *)&d, sizeof d) < 0) {
        ESP_LOGW(TAG, "sonde non envoyee vers %s : %d", vers ? vers : "diffusion", errno);
        return false;
    }

    struct timeval tv;
    tv.tv_sec = attente_ms / 1000;
    tv.tv_usec = (attente_ms % 1000) * 1000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);

    char tampon[64];
    struct sockaddr_in source;
    socklen_t sl = sizeof source;
    int n = recvfrom(s, tampon, sizeof tampon - 1, 0, (struct sockaddr *)&source, &sl);
    if (n <= 0) {
        return false;
    }
    tampon[n] = 0;
    if (strncmp(tampon, DECOUV_MAGIC, strlen(DECOUV_MAGIC)) != 0) {
        return false;
    }

    const char *ip = inet_ntoa(source.sin_addr);
    if (ip == NULL) {
        return false;
    }
    strncpy(hote, ip, taille - 1);
    hote[taille - 1] = 0;
    return true;
}

esp_err_t decouverte_maitre(char *hote, size_t taille) {
    if (hote == NULL || taille < 16) {
        return ESP_ERR_INVALID_ARG;
    }

    int s = socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
    if (s < 0) {
        ESP_LOGE(TAG, "socket UDP impossible : %d", errno);
        return ESP_FAIL;
    }
    int oui = 1;
    setsockopt(s, SOL_SOCKET, SO_BROADCAST, &oui, sizeof oui);

    /* 1. Adresse memorisee, verifiee : un bail DHCP peut avoir change. */
    char memo[16] = {0};
    if (lire_memoire(memo, sizeof memo)) {
        if (sonder(s, memo, ATTENTE_DIRECTE_MS, hote, taille)) {
            ESP_LOGI(TAG, "maitre confirme a l'adresse memorisee %s", hote);
            close(s);
            return ESP_OK;
        }
        ESP_LOGW(TAG, "adresse memorisee %s muette, recherche en diffusion", memo);
    }

    /* 2. Diffusion. Trois essais : la premiere trame se perd parfois quand
       l'interface vient de s'associer. */
    for (int essai = 1; essai <= 3; essai++) {
        if (sonder(s, NULL, ATTENTE_DIFFUSION_MS, hote, taille)) {
            ESP_LOGI(TAG, "maitre trouve en diffusion (essai %d) : %s", essai, hote);
            ecrire_memoire(hote);
            close(s);
            return ESP_OK;
        }
        ESP_LOGW(TAG, "aucune reponse, essai %d sur 3", essai);
    }
    close(s);

    /* 3. Banc de test : adresse imposee a la compilation. Jamais dans le
       depot, jamais dans un firmware livre. */
#ifdef DRIZZLE_MAITRE
    strncpy(hote, DRIZZLE_MAITRE, taille - 1);
    hote[taille - 1] = 0;
    ESP_LOGW(TAG, "maitre impose a la compilation : %s", hote);
    return ESP_OK;
#else
    ESP_LOGE(TAG, "aucun maitre sur le reseau");
    return ESP_ERR_NOT_FOUND;
#endif
}
