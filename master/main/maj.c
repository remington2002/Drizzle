#include <string.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include "esp_log.h"
#include "esp_err.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_ota_ops.h"
#include "esp_heap_caps.h"
#include "esp_https_ota.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "version.h"
#include "maj.h"
#include "horloge.h"
#include "reglages.h"
#include "journal.h"
#include "wifi_sta.h"

static const char *TAG = "maj";

/* Taille maximale de la reponse GitHub qu'on accepte de garder.
 *
 * On ne garde que le DEBUT : le tag est dans les premiers octets du JSON, et
 * garder la reponse entiere ne servirait a rien. C'etait 8 Ko, et ca a casse
 * une vraie mise a jour : la release 0.1.1 pesait 10 596 o, la reponse etait
 * coupee au milieu, l'analyse JSON echouait, et le maitre annoncait
 * tranquillement « a jour » alors qu'une version plus recente existait.
 *
 * Depuis, on n'analyse plus le JSON du tout : le tag est extrait au fil de
 * l'eau, donc la taille de la reponse n'a plus d'importance. */
#define REPONSE_MAX  2048

static char s_reponse[REPONSE_MAX];
static int  s_reponse_len = 0;
static char s_version_dispo[24] = {0};    /* seulement si plus recente */
/* Ce que GitHub publie, que ce soit plus recent ou non. Il faut les deux :
   « aucune release » et « la meme version » ne veulent pas dire la meme chose,
   et l'utilisateur qui installe un kit doit pouvoir voir ce qui existe. */
static char s_version_distante[24] = {0};

/* Verrou d'arrosage. Volatile : lu par les taches HTTP et mesure, ecrit par la
   tache de mise a jour. Un bool suffit -- il n'y a pas d'etat intermediaire a
   proteger, et deux ecritures concurrentes disent la meme chose. */
static volatile bool s_arrosage_verrouille = false;
static char s_verrou_raison[48] = {0};

/* Heure de la derniere interrogation reussie, en ms depuis le demarrage.
   0 = jamais interroge. L'interface s'en sert pour dire « verifie il y a
   12 min » plutot qu'un « a jour » qui ne prouve rien. */
static volatile int64_t s_derniere_verif_ms = 0;
/* Demande de verification immediate, posee par l'interface. */
static volatile bool s_forcer = false;

/* Depot GitHub ("owner/repo"), copie ici : l'installation en a besoin et la
   tache de verification ne la garde pas. */
static char s_depot[64] = {0};

/* Installation en cours, et la derniere erreur rencontree. */
static volatile bool s_installation_en_cours = false;
static char s_erreur_installation[80] = {0};

/* L'image courante a-t-elle ete confirmee valide ? Avec le rollback active,
   une image fraichement installee demarre en « pending verify » : si on ne la
   confirme pas, le bootloader revient a l'ancienne version au redemarrage
   suivant. Le symptome est parfaitement silencieux -- l'installation reussit,
   puis la version disparait. */
static bool s_image_confirmee = false;

/* ---------------------------------------------------------------- */
/* Interrogation de GitHub                                           */
/* ---------------------------------------------------------------- */

/* Tag trouve au fil de l'eau, sans analyse JSON et sans limite de taille. */
static char s_tag[24] = {0};
static bool s_tag_trouve = false;

/* Cherche `"tag_name" : "..."` dans ce qui est arrive jusqu'ici. Appele apres
   chaque morceau : le motif peut etre coupe entre deux morceaux, d'ou la
   recherche sur le tampon complet a chaque fois. */
static void chercher_tag(void)
{
    if (s_tag_trouve) {
        return;
    }
    const char *cle = "\"tag_name\"";
    const char *p = strstr(s_reponse, cle);
    if (p == NULL) {
        return;
    }
    p = strchr(p, ':');
    if (p != NULL) {
        p = strchr(p, '"');
    }
    if (p == NULL) {
        return;
    }
    p++;
    const char *fin = strchr(p, '"');
    if (fin == NULL) {
        /* Valeur pas encore complete : on attend le morceau suivant. */
        return;
    }
    size_t n = (size_t)(fin - p);
    if (n == 0 || n >= sizeof(s_tag)) {
        return;
    }
    memcpy(s_tag, p, n);
    s_tag[n] = '\0';
    s_tag_trouve = true;
}

static esp_err_t sur_donnees(esp_http_client_event_t *ev)
{
    if (ev->event_id == HTTP_EVENT_ON_DATA) {
        int place = REPONSE_MAX - s_reponse_len - 1;
        if (place > 0) {
            int n = ev->data_len < place ? ev->data_len : place;
            memcpy(s_reponse + s_reponse_len, ev->data, (size_t)n);
            s_reponse_len += n;
            s_reponse[s_reponse_len] = '\0';
            chercher_tag();
        }
        /* Au-dela, on ignore la suite : ce qui nous interesse est deja la. */
    }
    return ESP_OK;
}

/* Cherche "tag_name":"v1.2.3" dans la reponse JSON.
   Evite d'embarquer cJSON dans le maitre pour une seule valeur. */

static bool verifier_une_fois(const char *depot)
{
    char url[128];
    snprintf(url, sizeof(url), "https://api.github.com/repos/%s/releases/latest", depot);

    s_reponse_len = 0;
    s_reponse[0] = '\0';
    s_tag[0] = '\0';
    s_tag_trouve = false;

    esp_http_client_config_t cfg = {
        .url = url,
        .event_handler = sur_donnees,
        .timeout_ms = 10000,
        /* Le certificat est verifie : sans ca, un faux GitHub pourrait annoncer
           une version bidon. On ne telecharge pas encore au nom de cette
           information, mais laisser une porte ouverte pour un numero de version
           n'apporte rien. Le bundle evite d'embarquer un fichier de racines a
           la main. */
        .crt_bundle_attach = esp_crt_bundle_attach,
    };

    esp_http_client_handle_t cli = esp_http_client_init(&cfg);
    if (cli == NULL) {
        return false;
    }
    esp_http_client_set_header(cli, "User-Agent", "drizzle-master");

    esp_err_t err = esp_http_client_perform(cli);
    int statut = esp_http_client_get_status_code(cli);
    esp_http_client_cleanup(cli);

    if (err != ESP_OK) {
        ESP_LOGW(TAG, "GitHub injoignable : %s", esp_err_to_name(err));
        return false;
    }
    /* GitHub a repondu : la verification a bien eu lieu, meme si la reponse
       est un 404 (aucune release publiee). Sans cette ligne, l'interface
       affichait « jamais verifie » alors que le boitier venait d'interroger
       GitHub -- un mensonge qui fait croire a une tache morte. */
    s_derniere_verif_ms = esp_timer_get_time() / 1000;
    if (statut != 200) {
        /* 404 = aucune release publiee. Ce n'est pas une panne. */
        s_version_distante[0] = '\0';
        s_version_dispo[0] = '\0';
        ESP_LOGI(TAG, "GitHub repond %d (aucune release ?)", statut);
        return false;
    }

    if (!s_tag_trouve) {
        /* Un JSON sans tag_name n'est pas une reponse de release : on le dit,
           au lieu de garder l'ancienne version et de faire croire a un « a
           jour ». C'est exactement le mensonge qui a cache la 0.1.1. */
        ESP_LOGW(TAG, "reponse sans tag_name (%d octets lus)", s_reponse_len);
        journal_noter("verification de mise a jour : reponse illisible");
        return false;
    }
    const char *tag = s_tag;

    maj_comparaison_t c = maj_comparer(ARROSAGE_VERSION, tag);
    snprintf(s_version_distante, sizeof(s_version_distante), "%s", tag);
    ESP_LOGI(TAG, "locale %s, GitHub %s", ARROSAGE_VERSION, tag);

    if (c == MAJ_PLUS_RECENTE) {
        snprintf(s_version_dispo, sizeof(s_version_dispo), "%s", tag);
        ESP_LOGI(TAG, "mise a jour disponible : %s", tag);
        journal_noter("version %s disponible (installee : %s)", tag, ARROSAGE_VERSION);
    } else if (c == MAJ_PLUS_ANCIENNE) {
        ESP_LOGW(TAG, "GitHub publie une version plus ancienne (%s) : ignoree", tag);
    } else {
        s_version_dispo[0] = '\0';
        ESP_LOGI(TAG, "a jour");
    }
    return true;
}

/*
 * La verification se programme : des jours coches et une heure, en heure
 * locale. Pas d'intervalle fixe -- « toutes les heures » verifiait 24 fois par
 * jour pour une release qui parait une fois par mois, et ne tombait jamais a
 * l'heure ou l'utilisateur avait dit.
 *
 * Le creneau se repere par (jour UTC, heure locale) : deux tours dans la meme
 * heure donnent le meme numero, donc une seule verification, meme si la tache
 * boucle chaque seconde.
 */
static int64_t creneau_actuel(struct tm *tm_local)
{
    time_t maintenant = time(NULL);
    localtime_r(&maintenant, tm_local);
    return (int64_t)(maintenant / 86400) * 24 + tm_local->tm_hour;
}

static void tache_maj(void *arg)
{
    const char *depot = arg;
    int64_t creneau_fait = -1;

    while (true) {
        /* Confirmation de l'image : des que le reseau est la, la version qui
           tourne a fait ses preuves. Avec le rollback active, une image
           installee demarre en « pending verify » et le bootloader revient a
           l'ancienne version au redemarrage suivant si personne ne la confirme.
           On ne journalise que si une image etait effectivement en attente :
           sinon chaque demarrage norme ecrirait une ligne pour rien. */
        if (!s_image_confirmee && wifi_sta_ip() != NULL) {
            s_image_confirmee = true;
            esp_ota_img_states_t etat;
            const esp_partition_t *courante = esp_ota_get_running_partition();
            if (courante != NULL &&
                esp_ota_get_state_partition(courante, &etat) == ESP_OK &&
                etat == ESP_OTA_IMG_PENDING_VERIFY) {
                esp_err_t e = esp_ota_mark_app_valid_cancel_rollback();
                if (e == ESP_OK) {
                    journal_noter("mise a jour %s confirmee (reseau ok)", ARROSAGE_VERSION);
                } else {
                    journal_noter("confirmation de l'image impossible : %s",
                                  esp_err_to_name(e));
                }
            }
        }

        bool forcer = s_forcer;
        if (forcer) {
            s_forcer = false;
        }

        if (forcer) {
            verifier_une_fois(depot);
            creneau_fait = -1;   /* une verite forcee ne compte pas comme creneau */
        } else if (reglages_maj_auto() && horloge_synchronisee()) {
            /* Sans heure fiable, pas de programmation : on ne sait pas quel
               jour on est. Et sans heure, il n'y a pas eu de NTP -- donc pas
               d'Internet, donc rien a verifier de toute facon. */
            struct tm tm_local;
            int64_t creneau = creneau_actuel(&tm_local);
            bool jour_coche = (reglages_maj_jours() & (1u << tm_local.tm_wday)) != 0;
            if (jour_coche && tm_local.tm_hour == reglages_maj_heure() &&
                creneau != creneau_fait) {
                creneau_fait = creneau;
                verifier_une_fois(depot);
            }
        }
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

esp_err_t maj_demarrer(const char *depot)
{
    if (depot == NULL || depot[0] == '\0') {
        return ESP_ERR_INVALID_ARG;
    }
    /* Le depot est aussi necessaire a l'installation : elle construit l'URL du
       binaire a partir du tag, sans relire la reponse de GitHub. */
    snprintf(s_depot, sizeof(s_depot), "%s", depot);
    /* 8 Ko de pile : une requete TLS plus l'analyse de la reponse. */
    BaseType_t ok = xTaskCreate(tache_maj, "maj", 8192, (void *)depot, 2, NULL);
    return (ok == pdPASS) ? ESP_OK : ESP_ERR_NO_MEM;
}

void maj_verrouiller_arrosage(bool verrouille, const char *raison)
{
    if (s_arrosage_verrouille == verrouille) {
        return;
    }
    s_arrosage_verrouille = verrouille;
    snprintf(s_verrou_raison, sizeof(s_verrou_raison), "%s",
             (raison != NULL) ? raison : "");
    /* Journalise : si un sol se desseche, on doit pouvoir prouver que la pompe
       etait suspendue par une mise a jour et non par une panne. */
    /* A la levee, la raison ne veut plus rien dire : « arrosage rendu :
       mise a jour » se lirait comme une seconde suspension. */
    if (verrouille) {
        journal_noter("arrosage suspendu : %s",
                      s_verrou_raison[0] ? s_verrou_raison : "mise a jour");
    } else {
        journal_noter("arrosage rendu");
    }
    ESP_LOGW(TAG, "arrosage %s (%s)", verrouille ? "suspendu" : "rendu",
             s_verrou_raison[0] ? s_verrou_raison : "-");
}

bool maj_arrosage_verrouille(void)
{
    return s_arrosage_verrouille;
}

const char *maj_verrou_raison(void)
{
    return s_verrou_raison;
}

const char *maj_version_distante(void)
{
    return s_version_distante;
}

const char *maj_version_disponible(void)
{
    return s_version_dispo[0] ? s_version_dispo : NULL;
}

int64_t maj_derniere_verification_s(void)
{
    if (s_derniere_verif_ms == 0) {
        return -1;   /* jamais verifie */
    }
    return (esp_timer_get_time() / 1000 - s_derniere_verif_ms) / 1000;
}

void maj_verifier_maintenant(void)
{
    s_forcer = true;
}

/* ---------------------------------------------------------------- */
/* Installation                                                      */
/* ---------------------------------------------------------------- */

#define TAILLE_URL 200

static void tache_installer(void *arg)
{
    (void)arg;

    char version[24];
    snprintf(version, sizeof(version), "%s", s_version_dispo);
    /* Le tag porte le « v » du tag Git, pas le nom du fichier publie. */
    const char *v = (version[0] == 'v') ? version + 1 : version;

    char url[TAILLE_URL];
    snprintf(url, sizeof(url),
             "https://github.com/%s/releases/download/%s/drizzle-maitre-%s.bin",
             s_depot, version, v);

    ESP_LOGI(TAG, "installation de %s : %s", version, url);
    journal_noter("installation de la version %s", version);

    /* Diagnostic temporaire : une connexion TLS qui echoue sans dire pourquoi
       ne se diagnostique pas a distance. */
    ESP_LOGI(TAG, "tas libre %u o, plus gros bloc %u o",
             (unsigned)esp_get_free_heap_size(),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
    esp_log_level_set("esp_http_client", ESP_LOG_DEBUG);
    esp_log_level_set("HTTP_CLIENT", ESP_LOG_DEBUG);
    esp_log_level_set("esp-tls", ESP_LOG_DEBUG);
    esp_log_level_set("esp_https_ota", ESP_LOG_DEBUG);
    esp_log_level_set("mbedtls", ESP_LOG_DEBUG);

    /* Le verrou est pose AVANT le premier octet telecharge. Suspendre une pompe
       apres avoir commence a ecrire la flash, c'est deja trop tard. */
    maj_verrouiller_arrosage(true, "installation en cours");

    /* L'image est verifiee par esp_https_ota : structure, somme de controle et
       longueur. TLS avec le bundle de certificats : un faux GitHub ne peut pas
       pousser un binaire. La signature d'image (Secure Boot) reste a faire --
       c'est une decision produit, pas un oubli. */
    esp_http_client_config_t http = {
        .url = url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 60000,
        .keep_alive_enable = true,
    };
    esp_https_ota_config_t cfg = {
        .http_config = &http,
    };

    esp_err_t err = esp_https_ota(&cfg);
    if (err == ESP_OK) {
        journal_noter("version %s installee, redemarrage", version);
        ESP_LOGI(TAG, "image ecrite, redemarrage dans 2 s");
        /* Deux secondes : le temps que la reponse HTTP parte et que la ligne de
           journal atteigne la NVS. Redemarrer tout de suite la tronque. */
        vTaskDelay(pdMS_TO_TICKS(2000));
        esp_restart();
    }

    snprintf(s_erreur_installation, sizeof(s_erreur_installation), "%s",
             esp_err_to_name(err));
    ESP_LOGE(TAG, "installation impossible : %s", esp_err_to_name(err));
    journal_noter("installation impossible : %s", esp_err_to_name(err));
    /* Rendre l'arrosage est le seul comportement sur : si l'installation a
       echoue, les plantes doivent retrouver leur arrosage sans intervention. */
    maj_verrouiller_arrosage(false, NULL);
    s_installation_en_cours = false;
    vTaskDelete(NULL);
}

esp_err_t maj_installer_demarrer(void)
{
    if (s_version_dispo[0] == '\0' || s_depot[0] == '\0') {
        return ESP_ERR_INVALID_STATE;
    }
    if (s_installation_en_cours) {
        return ESP_ERR_INVALID_STATE;
    }
    s_installation_en_cours = true;
    s_erreur_installation[0] = '\0';
    /* 10 Ko de pile : TLS et esp_https_ota qui ecrit par morceaux. */
    if (xTaskCreate(tache_installer, "ota", 10240, NULL, 2, NULL) != pdPASS) {
        s_installation_en_cours = false;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

bool maj_installation_en_cours(void)
{
    return s_installation_en_cours;
}

const char *maj_erreur_installation(void)
{
    return s_erreur_installation;
}
