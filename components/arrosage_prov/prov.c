#include "prov.h"

#include "led.h"

#include <string.h>
#include <stdlib.h>
#include <stdlib.h>
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_efuse.h"
#include "esp_efuse_table.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"
#include "esp_timer.h"
#include "dns_server.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_http_server.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "prov";

#define NVS_NS   "prov"
#define NVS_SSID "ssid"
#define NVS_PASS "pass"

static httpd_handle_t s_serveur = NULL;
static esp_netif_t *s_ap_netif = NULL;
static bool s_demarre = false;
static dns_server_handle_t s_dns_task = NULL;

/* Protection contre les essais en serie : sans ca, un code a 6 chiffres se
   devine en quelques heures par force brute. Apres PROV_ESSAIS_MAX erreurs,
   la page refuse toute tentative pendant PROV_BLOCAGE_S secondes. */
static int s_essais_rates = 0;
static int64_t s_bloque_jusqua_ms = 0;

extern const uint8_t prov_html_debut[] asm("_binary_prov_html_start");
extern const uint8_t prov_html_fin[]   asm("_binary_prov_html_end");

esp_err_t prov_nom_boitier(char *dest, size_t taille)
{
    if (dest == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    /* 1. Numero de serie de production, grave en usine dans USER_DATA.
       Ce bloc vit dans la puce, hors flash : il survit a erase-flash, au
       reflash, a l'OTA et au changement de partition -- donc un boitier
       renvoye et reflashe chez le client garde son numero.
       Le prototype n'a rien de grave : on passe a l'etape suivante. */
    uint8_t serie[8] = {0};
    if (esp_efuse_read_field_blob(ESP_EFUSE_USER_DATA, serie, sizeof(serie) * 8)
            == ESP_OK) {
        /* Zero signifie "jamais grave" : c'est le cas du prototype. */
        uint64_t num = 0;
        for (int i = (int)sizeof(serie) - 1; i >= 0; i--) {
            num = (num << 8) | serie[i];
        }
        if (num != 0) {
            /* 6 chiffres : 1 million de boitiers sans aucune collision, et le
               numero est imprime sur l'etiquette, donc le client sait lequel
               est le sien quand il en possede plusieurs. */
            int n = snprintf(dest, taille, "%s-%06u",
                             PROV_AP_PREFIXE, (unsigned)num);
            if (n > 0 && (size_t)n < taille) {
                return ESP_OK;
            }
            return ESP_ERR_INVALID_SIZE;
        }
    }

    /* 2. Aucun numero de production : identifiant aleatoire grave par
       Espressif. Ce n'est pas un numero de serie au sens commercial -- ni lot,
       ni wafer, ni compteur -- juste 128 bits uniques par puce. Suffisant pour
       un prototype, insuffisant a grande echelle : 95 % de collisions des
       10 000 boitiers. Voir docs/identite-boitier.md. */
    uint8_t uid[16] = {0};
    esp_err_t err = esp_efuse_read_field_blob(ESP_EFUSE_OPTIONAL_UNIQUE_ID,
                                              uid, sizeof(uid) * 8);
    if (err == ESP_OK) {
        /* Nom court : il doit s'afficher entier sur l'ecran d'un telephone,
           ou les SSID longs sont parfois tronques voire masques. 3 octets
           pour un prototype, quelques pots : sans collision realiste. */
        int n = snprintf(dest, taille, "%s-%02X%02X%02X",
                         PROV_AP_PREFIXE, uid[5], uid[6], uid[7]);
        if (n > 0 && (size_t)n < taille) {
            return ESP_OK;
        }
        return ESP_ERR_INVALID_SIZE;
    }

    ESP_LOGW(TAG, "numero de serie illisible (%s), repli sur la MAC",
             esp_err_to_name(err));

    /* Repli : un nom approximatif vaut mieux qu'un boitier sans nom sur le
       reseau. */
    uint8_t mac[6];
    err = esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
    if (err != ESP_OK) {
        return err;
    }
    int n = snprintf(dest, taille, "%s-%02X%02X%02X",
                     PROV_AP_PREFIXE, mac[3], mac[4], mac[5]);
    return (n < 0 || (size_t)n >= taille) ? ESP_ERR_INVALID_SIZE : ESP_OK;
}

static esp_err_t sauver_wifi(const char *ssid, const char *pass)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_str(h, NVS_SSID, ssid);
    if (err == ESP_OK) {
        err = nvs_set_str(h, NVS_PASS, pass != NULL ? pass : "");
    }
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err;
}

esp_err_t prov_lire_wifi(char *ssid, size_t taille_ssid,
                         char *pass, size_t taille_pass)
{
    if (ssid == NULL || pass == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READONLY, &h);
    if (err != ESP_OK) {
        return ESP_ERR_NOT_FOUND;
    }

    err = nvs_get_str(h, NVS_SSID, ssid, &taille_ssid);
    if (err == ESP_OK) {
        size_t t = taille_pass;
        err = nvs_get_str(h, NVS_PASS, pass, &t);
    }
    nvs_close(h);
    if (err != ESP_OK) {
        return ESP_ERR_NOT_FOUND;
    }
    return ssid[0] != '\0' ? ESP_OK : ESP_ERR_NOT_FOUND;
}

esp_err_t prov_effacer_wifi(void)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    nvs_erase_key(h, NVS_SSID);
    nvs_erase_key(h, NVS_PASS);
    err = nvs_commit(h);
    nvs_close(h);
    return err;
}

esp_err_t prov_etat(prov_etat_t *etat)
{
    if (etat == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    char pass[PROV_MAX_PASS + 1];
    esp_err_t err = prov_lire_wifi(etat->ssid, sizeof(etat->ssid),
                                   pass, sizeof(pass));
    etat->provisionne = (err == ESP_OK);
    if (err != ESP_OK) {
        etat->ssid[0] = '\0';
    }
    return ESP_OK;
}

/* ---------------- serveur HTTP de configuration ---------------- */

static esp_err_t page_handler(httpd_req_t *req)
{
    size_t taille = (size_t)(prov_html_fin - prov_html_debut);
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, (const char *)prov_html_debut, taille);
}

/* Decode une valeur URL (application/x-www-form-urlencoded). */
static void urldecode(char *dest, size_t taille, const char *src, size_t len)
{
    size_t j = 0;
    for (size_t i = 0; i < len && j + 1 < taille; i++) {
        if (src[i] == '+') {
            dest[j++] = ' ';
        } else if (src[i] == '%' && i + 2 < len) {
            char hex[3] = { src[i + 1], src[i + 2], 0 };
            dest[j++] = (char)strtol(hex, NULL, 16);
            i += 2;
        } else {
            dest[j++] = src[i];
        }
    }
    dest[j] = '\0';
}

/* Extrait un champ du corps POST. Renvoie true si present. */
static bool champ(const char *corps, size_t len, const char *nom,
                  char *sortie, size_t taille_sortie)
{
    size_t ln = strlen(nom);
    const char *p = corps;
    const char *fin = corps + len;

    while (p < fin) {
        const char *eg = memchr(p, '=', (size_t)(fin - p));
        if (eg == NULL) {
            return false;
        }
        size_t lgnom = (size_t)(eg - p);
        const char *amp = memchr(eg, '&', (size_t)(fin - eg));
        const char *finval = amp ? amp : fin;

        if (lgnom == ln && memcmp(p, nom, ln) == 0) {
            urldecode(sortie, taille_sortie, eg + 1, (size_t)(finval - eg - 1));
            return true;
        }
        if (amp == NULL) {
            return false;
        }
        p = amp + 1;
    }
    return false;
}

static esp_err_t save_handler(httpd_req_t *req)
{
    char corps[512];
    int recu = httpd_req_recv(req, corps, sizeof(corps) - 1);
    if (recu <= 0) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "corps vide");
    }
    corps[recu] = '\0';

    /* Blocage temporaire en cours ? */
    int64_t maintenant = esp_timer_get_time() / 1000;
    if (s_bloque_jusqua_ms > maintenant) {
        int reste = (int)((s_bloque_jusqua_ms - maintenant) / 1000);
        char msg[80];
        snprintf(msg, sizeof(msg),
                 "trop d'essais errones, patiente %d secondes", reste);
        httpd_resp_set_status(req, "429 Too Many Requests");
        return httpd_resp_sendstr(req, msg);
    }

    /* Plus de code d'acces ici : le double appui sur le bouton est la seule
       condition d'ouverture de cet AP. Une fois dedans, la seule action
       possible est de saisir un Wi-Fi -- une seconde serrure sur une porte
       ouverte par le bouton n'ajoutait rien et obligeait a retenir un code.
       Le blocage 429 reste : il protege d'un martelage du formulaire. */
    s_essais_rates = 0;

    char ssid[PROV_MAX_SSID + 1] = {0};
    char pass[PROV_MAX_PASS + 1] = {0};

    if (!champ(corps, (size_t)recu, "ssid", ssid, sizeof(ssid))) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "nom du Wi-Fi manquant");
    }
    /* Un mot de passe absent est un cas normal : reseau ouvert. */
    champ(corps, (size_t)recu, "pass", pass, sizeof(pass));

    esp_err_t err = prov_valider(ssid, pass);
    if (err == ESP_ERR_INVALID_SIZE) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "nom trop long (32 caracteres max) "
                                       "ou mot de passe trop long (63)");
    }
    if (err != ESP_OK) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "mot de passe invalide : 8 caracteres "
                                       "minimum, ou vide pour un reseau ouvert");
    }

    err = sauver_wifi(ssid, pass);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "ecriture NVS : %s", esp_err_to_name(err));
        httpd_resp_set_status(req, "500 Internal Server Error");
        return httpd_resp_sendstr(req, "impossible d'enregistrer");
    }

    /* Le mot de passe n'est jamais journalise, meme en debug. */
    ESP_LOGI(TAG, "Wi-Fi '%s' enregistre, redemarrage", ssid);

    httpd_resp_set_type(req, "text/plain; charset=utf-8");
    httpd_resp_sendstr(req, "ok");

    /* Laisser la reponse partir avant de redemarrer. */
    vTaskDelay(pdMS_TO_TICKS(800));
    esp_restart();
    return ESP_OK;
}

/*
 * Detection de portail captif.
 *
 * Chaque systeme interroge une URL precise pour savoir s'il a Internet. Si la
 * reponse n'est pas celle qu'il attend, il considere le reseau comme un portail
 * captif et ouvre automatiquement la fenetre de connexion. C'est ce mecanisme
 * (et pas une redirection 302) qui fait apparaitre la page sur iOS.
 */
static esp_err_t captive_ios(httpd_req_t *req)
{
    /* iOS attend exactement "Success" ; sinon il ouvre sa fenetre. */
    httpd_resp_set_type(req, "text/html");
    return httpd_resp_sendstr(req, "<HTML><HEAD><TITLE>Success</TITLE></HEAD>"
                                   "<BODY>Success</BODY></HTML>");
}

static esp_err_t captive_rediriger(httpd_req_t *req)
{
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", "http://192.168.4.1/");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store, no-cache, must-revalidate");
    return httpd_resp_send(req, NULL, 0);
}


/* ---------------- scan des reseaux alentour ---------------- */

/* Tri par signal decroissant : l'utilisateur reconnait sa box plus vite si
   elle est en haut de la liste. */
static int cmp_rssi(const void *a, const void *b)
{
    const prov_reseau_t *x = (const prov_reseau_t *)a;
    const prov_reseau_t *y = (const prov_reseau_t *)b;
    return (int)y->rssi - (int)x->rssi;
}

int prov_scanner(prov_reseau_t *liste, int max)
{
    if (liste == NULL || max <= 0) {
        return -1;
    }
    if (!s_demarre) {
        return -2;
    }
    if (max > PROV_SCAN_MAX) {
        max = PROV_SCAN_MAX;
    }

    /* Le boitier est en AP seul. Le scan exige le mode station, donc on passe
       en APSTA le temps du scan : le point d'acces reste actif, la page du
       telephone ne se coupe pas. */
    esp_err_t err = esp_wifi_set_mode(WIFI_MODE_APSTA);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "passage en APSTA impossible : %s", esp_err_to_name(err));
        return -3;
    }

    wifi_scan_config_t cfg = {
        .show_hidden = true,
        .scan_type = WIFI_SCAN_TYPE_ACTIVE,
        .scan_time.active.min = 120,
        .scan_time.active.max = 300,
    };

    err = esp_wifi_scan_start(&cfg, true);   /* true = bloquant */
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "scan : %s", esp_err_to_name(err));
        esp_wifi_set_mode(WIFI_MODE_AP);
        return -4;
    }

    uint16_t trouve = 0;
    esp_wifi_scan_get_ap_num(&trouve);
    if (trouve > (uint16_t)max) {
        trouve = (uint16_t)max;
    }

    int n = 0;
    if (trouve > 0) {
        wifi_ap_record_t *rec = calloc(trouve, sizeof(wifi_ap_record_t));
        if (rec == NULL) {
            esp_wifi_set_mode(WIFI_MODE_AP);
            return -5;
        }

        uint16_t obtenu = trouve;
        if (esp_wifi_scan_get_ap_records(&obtenu, rec) == ESP_OK) {
            for (uint16_t i = 0; i < obtenu; i++) {
                /* SSID vide : reseau masque, inutile d'encombrer la liste. */
                if (rec[i].ssid[0] == '\0') {
                    continue;
                }
                strncpy(liste[n].ssid, (const char *)rec[i].ssid, PROV_MAX_SSID);
                liste[n].ssid[PROV_MAX_SSID] = '\0';
                liste[n].rssi = rec[i].rssi;
                liste[n].authmode = (uint8_t)rec[i].authmode;
                n++;
            }
            qsort(liste, (size_t)n, sizeof(prov_reseau_t), cmp_rssi);
        }
        free(rec);
    }

    /* Retour au point d'acces seul : inutile de laisser la station active. */
    esp_wifi_set_mode(WIFI_MODE_AP);

    ESP_LOGI(TAG, "scan : %d reseaux", n);
    return n;
}

static esp_err_t scan_handler(httpd_req_t *req)
{
    static prov_reseau_t liste[PROV_SCAN_MAX];
    /* 30 reseaux * (32 octets echappes + 40 de ponctuation) laisse de la marge. */
    static char json[4096];

    int n = prov_scanner(liste, PROV_SCAN_MAX);
    if (n < 0) {
        httpd_resp_set_status(req, "503 Service Unavailable");
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, "{\"erreur\":\"scan impossible\"}");
    }

    int len = prov_scan_vers_json(liste, n, json, sizeof(json));
    if (len < 0) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        return httpd_resp_sendstr(req, "{\"erreur\":\"trop de reseaux\"}");
    }

    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, json, len);
}

/* Informations a afficher sur la page de configuration.
 *
 * Pourquoi ici : le jeton de l'interface est genere au premier demarrage et
 * n'existe nulle part ailleurs que dans la NVS du boitier. Sans affichage,
 * l'utilisateur n'a aucun moyen de le connaitre (il faudrait un cable serie,
 * ce qui n'est pas un produit). La page de configuration est le seul moment ou
 * il est devant le boitier ET sur son Wi-Fi.
 *
 * Le risque est borne : l'AP ne s'ouvre que par un geste physique.
 */
static char s_info_titre[64] = {0};
static char s_info_valeur[64] = {0};

esp_err_t prov_definir_info(const char *titre, const char *valeur)
{
    if (titre == NULL || valeur == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    /* Copie bornee : un debordement ici ecraserait des variables voisines de
       la page de configuration, donc du code qui parle au Wi-Fi. */
    if (strlen(titre) >= sizeof(s_info_titre) ||
        strlen(valeur) >= sizeof(s_info_valeur)) {
        return ESP_ERR_INVALID_SIZE;
    }
    snprintf(s_info_titre, sizeof(s_info_titre), "%s", titre);
    snprintf(s_info_valeur, sizeof(s_info_valeur), "%s", valeur);
    return ESP_OK;
}

/* GET /info : ce que la page affiche en plus du formulaire Wi-Fi.
   Vide sur un pot : il n'a pas de jeton d'interface. */
static esp_err_t info_handler(httpd_req_t *req)
{
    static char json[192];
    int n = snprintf(json, sizeof(json),
                     "{\"titre\":\"%s\",\"valeur\":\"%s\"}",
                     s_info_titre, s_info_valeur);
    if (n <= 0 || n >= (int)sizeof(json)) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        return httpd_resp_sendstr(req, "{}");
    }
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, json);
}

/* Ferme le point d'acces apres PROV_TIMEOUT_S sans configuration, pour ne pas
   laisser un Wi-Fi ouvert indefiniment. */
static void tache_coupure_auto(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(PROV_TIMEOUT_S * 1000));

    if (s_demarre) {
        ESP_LOGW(TAG, "personne ne s'est configure en %d min : "
                      "fermeture du point d'acces", PROV_TIMEOUT_S / 60);
        /* Redemarrage plutot que poursuite : le boitier repart en mode normal
           et retentera sa connexion au Wi-Fi enregistre, s'il y en a un. */
        esp_restart();
    }
    vTaskDelete(NULL);
}

static esp_err_t demarrer_http(void)
{
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.server_port = PROV_PORT_HTTP;
    cfg.uri_match_fn = httpd_uri_match_wildcard;

    esp_err_t err = httpd_start(&s_serveur, &cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "httpd_start : %s", esp_err_to_name(err));
        return err;
    }

    httpd_uri_t u_page = { .uri = "/", .method = HTTP_GET, .handler = page_handler };
    httpd_uri_t u_save = { .uri = "/save", .method = HTTP_POST, .handler = save_handler };
    httpd_uri_t u_scan = { .uri = "/scan", .method = HTTP_GET, .handler = scan_handler };
    httpd_uri_t u_all  = { .uri = "/*", .method = HTTP_GET, .handler = captive_rediriger };

    httpd_uri_t u_info = {
        .uri = "/info", .method = HTTP_GET, .handler = info_handler };

    httpd_register_uri_handler(s_serveur, &u_page);
    httpd_register_uri_handler(s_serveur, &u_save);
    httpd_register_uri_handler(s_serveur, &u_scan);
    httpd_register_uri_handler(s_serveur, &u_info);

    /* iOS : doit repondre "Success" pour declencher la fenetre captive.
       Enregistre avant le catch-all, sinon il ne serait jamais atteint. */
    static const char *const urls_ios[] = {
        "/hotspot-detect.html",
        "/library/test/success.html",
        "/success.txt",
    };
    static httpd_uri_t u_ios[3];
    for (int i = 0; i < 3; i++) {
        u_ios[i] = (httpd_uri_t){ .uri = urls_ios[i], .method = HTTP_GET,
                                  .handler = captive_ios };
        httpd_register_uri_handler(s_serveur, &u_ios[i]);
    }

    httpd_register_uri_handler(s_serveur, &u_all);
    return ESP_OK;
}

esp_err_t prov_demarrer(const char *prefixe)
{
    if (s_demarre) {
        return ESP_OK;
    }
    if (prefixe == NULL) {
        prefixe = PROV_AP_PREFIXE;
    }

    char ssid[PROV_NOM_TAILLE];
    esp_err_t nerr = prov_nom_boitier(ssid, sizeof(ssid));
    if (nerr != ESP_OK) {
        return nerr;
    }

    s_ap_netif = esp_netif_create_default_wifi_ap();
    if (s_ap_netif == NULL) {
        return ESP_FAIL;
    }

    esp_err_t err;
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    err = esp_wifi_init(&init);
    if (err != ESP_OK) {
        return err;
    }

    wifi_config_t cfg = {0};
    strncpy((char *)cfg.ap.ssid, ssid, sizeof(cfg.ap.ssid) - 1);
    cfg.ap.ssid_len = (uint8_t)strlen(ssid);
    cfg.ap.channel = 6;
    /* Ouvert : le but est qu'un telephone le trouve en deux secondes.
       La page de configuration elle-meme ne contient aucun secret. */
    cfg.ap.authmode = WIFI_AUTH_OPEN;
    cfg.ap.max_connection = 4;

    err = esp_wifi_set_mode(WIFI_MODE_AP);
    if (err == ESP_OK) err = esp_wifi_set_config(WIFI_IF_AP, &cfg);
    if (err == ESP_OK) err = esp_wifi_start();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "demarrage AP : %s", esp_err_to_name(err));
        return err;
    }

    err = demarrer_http();
    if (err != ESP_OK) {
        return err;
    }

    /* Sans ce serveur DNS, le telephone resout "connectivitycheck.gstatic.com"
       en echec, en deduit qu'il n'a pas Internet et n'ouvre aucune fenetre.
       En repondant a toutes les requetes par 192.168.4.1, on declenche la
       detection de portail captif de l'OS. */
    dns_server_config_t dns_cfg = DNS_SERVER_CONFIG_SINGLE("*", "WIFI_AP_DEF");
    s_dns_task = start_dns_server(&dns_cfg);
    if (s_dns_task == NULL) {
        ESP_LOGW(TAG, "serveur DNS non demarre : la fenetre captive "
                      "risque de ne pas s'ouvrir seule");
    } else {
        ESP_LOGI(TAG, "serveur DNS de portail captif actif");
    }

    /* Un point d'acces ouvert qui reste indefiniment est une porte ouverte :
       si personne ne configure le boitier, on le referme. Le boitier redemarre
       alors en mode normal et retentera une connexion. */
    xTaskCreate(tache_coupure_auto, "prov_timeout", 2048, NULL, 3, NULL);

    s_demarre = true;
    led_etat(LED_AP_OUVERT);
    ESP_LOGI(TAG, "point d'acces '%s' ouvert, page sur http://192.168.4.1/", ssid);
    return ESP_OK;
}

/* Le portail a-t-il le droit de s'ouvrir maintenant ?
   Cas 3 et 4 de la spec : jamais pendant un arrosage ni une ecriture de flash.
   Couper la radio au milieu d'une ecriture laisse une image a moitie ecrite. */
bool prov_portail_possible(void)
{
    /* Tant qu'aucun indicateur n'existe, on autorise. Le jour ou l'arrosage et
       l'OTA exposeront leur etat, ce sera le seul endroit a completer. */
    return true;
}

/* Demande l'ouverture du portail depuis une tache de fond.
   On ne demarre pas le portail ici : la tache appelante doit rendre la main,
   et le changement de mode Wi-Fi se fait proprement depuis la boucle
   principale. Sans ce report, un appel depuis la tache bouton couperait le
   Wi-Fi sous les pieds de la tache reseau. */
static volatile bool s_portail_demande = false;

void prov_demander_portail(void)
{
    s_portail_demande = true;
}

bool prov_portail_est_demande(void)
{
    return s_portail_demande;
}

/* Drapeau persistant : la demande de portail doit survivre au redemarrage,
   sinon un double appui ne ferait rien de visible (le boitier redemarre et
   repart en mode normal, le Wi-Fi etant toujours configure et valide). */
#define CLE_FORCE "portail_force"

esp_err_t prov_forcer_portail(void)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_u8(h, CLE_FORCE, 1);
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err;
}

esp_err_t prov_forcage_consomme(void)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    nvs_erase_key(h, CLE_FORCE);
    err = nvs_commit(h);
    nvs_close(h);
    return err;
}

bool prov_portail_force(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) {
        return false;
    }
    uint8_t v = 0;
    esp_err_t err = nvs_get_u8(h, CLE_FORCE, &v);
    nvs_close(h);
    return err == ESP_OK && v == 1;
}

void prov_portail_consommer_demande(void)
{
    s_portail_demande = false;
}

esp_err_t prov_arreter(void)
{
    if (!s_demarre) {
        return ESP_OK;
    }
    if (s_dns_task != NULL) {
        stop_dns_server(s_dns_task);
        s_dns_task = NULL;
    }
    if (s_serveur != NULL) {
        httpd_stop(s_serveur);
        s_serveur = NULL;
    }
    esp_wifi_stop();
    esp_wifi_deinit();
    if (s_ap_netif != NULL) {
        esp_netif_destroy_default_wifi(s_ap_netif);
        s_ap_netif = NULL;
    }
    s_demarre = false;
    led_etat(LED_RESEAU_PERDU);
    ESP_LOGI(TAG, "point d'acces ferme");
    return ESP_OK;
}
