#include <string.h>
#include <stdio.h>
#include <stdbool.h>
#include <stdlib.h>
#include <time.h>
#include "cJSON.h"
#include "esp_log.h"
#include "appairage.h"
#include "auth.h"
#include "json.h"
#include "led.h"
#include "secrets.h"
#include "esp_err.h"
#include "esp_http_server.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "master.h"
#include "pots.h"
#include "maj.h"

/* Silence tolere avant de declarer un pot muet : trois reveils manques.
 *
 * Un pot reveille toutes les 5 minutes et dort entre-temps : 60 s de silence est
 * son etat NORMAL, pas une panne. Assez long pour absorber un redemarrage de box
 * ou une tache lente, assez court pour que « muet » veuille encore dire quelque
 * chose.
 *
 * Couplage assume : cette valeur suit REVEIL_S du firmware du noeud. Le jour ou
 * l'intervalle devient reglable par pot, le pot devra l'annoncer dans sa mesure
 * plutot que de le laisser deviner ici. */
#define POT_SILENCE_MAX_MS (15 * 60 * 1000)
#include "version.h"
#include "config.h"
#include "decide.h"
#include "horloge.h"
#include "reglages.h"
#include "index_especes.h"
#include "journal.h"
#include "prov.h"
#include "wifi_sta.h"

/* Serveur web du maitre : sert l'interface et expose l'etat des pots en JSON.

   L'interface est un fichier unique embarque dans le binaire (EMBED_TXTFILES).
   Pas de SPIFFS : un seul fichier, et une image SPIFFS de 896 Ko pour 40 Ko de
   page serait du gaspillage de flash. */

static const char *TAG = "http";

#define MAX_POTS  8

/* Etat d'un pot, tel qu'il est affiche dans l'interface. */
typedef struct {
    char nom[40];
    int  humidite;          /* % instantane ou -1 si inconnu (affichage) */
    int  humidite_lissee;   /* moyenne 30 s : c'est elle qui DECIDE l'arrosage */
    int  brut;              /* valeur ADC brute, instantanee */
    int  brut_lisse;
    int64_t vu_ms;          /* date de la derniere mesure (monotone) */
    int64_t vu_epoch_ms;    /* idem, heure absolue ; 0 si non synchronisee */
    int64_t premiere_vue_ms;/* premier contact depuis le demarrage du maitre */
    bool arrosage;
    bool sonde_hs;          /* la sonde ne repond plus (fils, alimentation) */
    bool configure;         /* une espece a ete choisie pour ce pot */
    pot_config_t cfg;       /* seuils COPIES ici a la configuration */
    char etiquette[40];     /* nom lisible de l'espece, garde avec les seuils */
    action_t action;        /* ce que le maitre decide pour ce pot */
} pot_t;

static pot_t s_pots[MAX_POTS];
static int   s_nb_pots = 0;
static SemaphoreHandle_t s_verrou = NULL;

extern const uint8_t prov_page_debut[] asm("_binary_index_html_start");
extern const uint8_t prov_page_fin[]   asm("_binary_index_html_end");
/* Le script de la page est un fichier a part, embarque separement. Dans un bloc
   unique, une apostrophe oubliee empechait le navigateur de definir TOUTES les
   fonctions : la page devenait muette, sans message d'erreur visible. */
extern const uint8_t app_js_debut[] asm("_binary_app_js_start");
extern const uint8_t app_js_fin[]   asm("_binary_app_js_end");

/* ---------------------------------------------------------------- */
/* Etat des pots, protege par un verrou                              */
/* ---------------------------------------------------------------- */

static pot_t *trouver_ou_creer(const char *nom)
{
    for (int i = 0; i < s_nb_pots; i++) {
        if (strcmp(s_pots[i].nom, nom) == 0) {
            return &s_pots[i];
        }
    }
    if (s_nb_pots >= MAX_POTS) {
        return NULL;
    }
    pot_t *p = &s_pots[s_nb_pots++];
    memset(p, 0, sizeof(*p));
    strncpy(p->nom, nom, sizeof(p->nom) - 1);
    p->humidite = -1;
    p->humidite_lissee = -1;
    p->brut_lisse = 0;
    /* La configuration a-t-elle ete enregistree lors d'une session
       precedente ? Un pot deja configure doit retrouver sa plante apres une
       coupure de courant : sans ca, la maison n'arroserait plus jusqu'a ce
       que quelqu'un rouvre l'interface. */
    p->configure = pots_lire(p->nom, &p->cfg);
    pots_etiquette(p->nom, p->etiquette, sizeof(p->etiquette));
    /* Sans espece, pas de seuil, donc pas d'arrosage. C'est volontaire --
       deviner l'espece d'une plante noierait la moitie des pots. */
    p->action = ACTION_RIEN;
    return p;
}

/* Une seule fonction decide, et elle interroge toujours le verrou de mise a
   jour. Deux appels a decide_action avec un booleen en dur, c'est la porte
   ouverte a un oubli : c'est exactement comme ca que le garde-fou a dormi
   jusqu'ici. */
static action_t action_pour(const pot_t *p)
{
    if (!p->configure || p->humidite_lissee < 0) {
        return ACTION_RIEN;
    }
    return decide_action(&p->cfg, (uint8_t)p->humidite_lissee,
                         maj_arrosage_verrouille());
}

/* Recalcule l'action de tous les pots. Un verrou qui ne prend effet qu'a la
   mesure suivante (2 s, mais 2 s de trop) laisserait une pompe demarrer apres
   l'annonce de l'arret. */
static void recalculer_actions(void)
{
    xSemaphoreTake(s_verrou, portMAX_DELAY);
    for (int i = 0; i < s_nb_pots; i++) {
        s_pots[i].action = action_pour(&s_pots[i]);
    }
    xSemaphoreGive(s_verrou);
}

/* Reponse d'erreur JSON, ecrite a UN seul endroit.
 *
 * Il y avait vingt-deux copies de « {"ok":false,"erreur":"..."} » a la main :
 * vingt-deux occasions d'oublier une accolade ou d'echapper un guillemet, et
 * une reponse invalide ne casse pas seulement l'appel en cours -- elle casse
 * l'analyse JSON cote page, donc l'affichage entier.
 *
 * @param statut statut HTTP ("400 Bad Request"), ou NULL pour laisser celui
 *               par defaut
 * @param code   identifiant court, sans guillemet ni antislash (il est insere
 *               tel quel dans la chaine JSON)
 */
static esp_err_t repondre_erreur(httpd_req_t *req, const char *statut, const char *code)
{
    if (statut != NULL) {
        httpd_resp_set_status(req, statut);
    }
    char corps[96];
    int n = snprintf(corps, sizeof(corps),
                     "{\"ok\":false,\"erreur\":\"%s\"}", code);
    if (n <= 0 || n >= (int)sizeof(corps)) {
        /* Le code fourni est trop long : c'est une erreur de programmation,
           pas une erreur de requete. On repond quand meme quelque chose de
           valide plutot que de tronquer une chaine JSON. */
        return httpd_resp_sendstr(req, "{\"ok\":false,\"erreur\":\"code trop long\"}");
    }
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, corps);
}

esp_err_t etat_maj(const char *nom, int humidite, int brut,
                   int humidite_lissee, int brut_lisse, bool arrosage)
{
    if (nom == NULL || s_verrou == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (xSemaphoreTake(s_verrou, pdMS_TO_TICKS(100)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    pot_t *p = trouver_ou_creer(nom);
    if (p == NULL) {
        xSemaphoreGive(s_verrou);
        return ESP_ERR_NO_MEM;
    }
    /* Retour apres une vraie coupure : c'est l'evenement qu'on veut retrouver
       dans le journal trois semaines plus tard. Sous 5 min, ce n'est pas une
       panne, et journaliser a chaque hoquet userait la flash pour rien. */
    if (p->vu_ms != 0 && (esp_timer_get_time() / 1000 - p->vu_ms) > 5 * 60 * 1000) {
        journal_noter("%s ne repondait plus depuis %d min",
                      p->nom, (int)((esp_timer_get_time() / 1000 - p->vu_ms) / 60000));
    }

    /* humidite < 0 = le pot parle mais sa sonde est muette. On journalise la
       bascule une seule fois : un fil debranche publierait sinon une ligne
       toutes les deux secondes. */
    bool hs = (humidite < 0);
    if (hs != p->sonde_hs) {
        journal_noter("%s : %s", p->nom,
                      hs ? "sonde muette (fils ?)" : "sonde revenue");
    }
    p->sonde_hs = hs;

    p->humidite = humidite;
    p->brut = brut;
    /* Une charge utile ancienne (ou un pot qui ne sait pas encore publier la
       moyenne) ne doit pas laisser une valeur perimee : on retombe sur
       l'instantane. */
    p->humidite_lissee = (humidite_lissee >= 0) ? humidite_lissee : humidite;
    p->brut_lisse = (brut_lisse > 0) ? brut_lisse : brut;
    p->arrosage = arrosage;
    p->vu_ms = esp_timer_get_time() / 1000;
    /* Date absolue de la mesure, pour l'affichage humain. Vaut 0 tant que
       l'heure n'est pas synchronisee : l'interface affichera alors un age
       relatif, qui reste juste meme sans heure absolue. */
    p->vu_epoch_ms = horloge_epoch_ms();
    p->premiere_vue_ms = (p->premiere_vue_ms == 0) ? p->vu_ms : p->premiere_vue_ms;

    /* La decision est recalculee a chaque mesure. Si aucune espece n'a ete
       choisie, on ne decide rien : un pot sans espece ne doit pas arroser. */
    /* Les seuils viennent du pot, pas du catalogue : une purge ou une mise a
       jour du catalogue ne peut donc pas changer l'arrosage d'une plante deja
       installee. On decide sur la moyenne : un pic de bruit de quelques
       comptes ne doit pas ouvrir une pompe. */
    p->action = action_pour(p);

    xSemaphoreGive(s_verrou);
    return ESP_OK;
}

/* ---------------------------------------------------------------- */
/* Pages                                                             */
/* ---------------------------------------------------------------- */

/* Autorisation des ecritures.
 *
 * REGLE : lire est ouvert, ecrire ne l'est pas.
 * Consulter l'humidite d'un pot n'apprend rien a personne ; installer un
 * firmware ou changer une consigne, si. Avant cette regle, n'importe quel
 * appareil du Wi-Fi pouvait lancer une mise a jour ou modifier l'arrosage
 * d'une plante, sans rien avoir a prouver.
 *
 * Le code circule dans un EN-TETE (X-Drizzle-Cle), pas dans un cookie :
 * un navigateur n'envoie pas d'en-tete personnalise sur une requete venue
 * d'un autre site, donc une page piegee ouverte dans le meme navigateur ne
 * peut pas agir a l'insu de l'utilisateur. C'est ce qui remplace un jeton
 * anti-CSRF, sans en avoir le poids.
 *
 * /appairage est exclu : un pot neuf n'a aucun code, il ne peut rien prouver.
 * Sa protection est ailleurs -- le geste physique sur le bouton du maitre.
 */
static bool ecriture_autorisee(httpd_req_t *req)
{
    if (req->method != HTTP_POST) {
        return true;
    }
    if (strcmp(req->uri, "/appairage") == 0) {
        return true;
    }
    char fournie[48] = { 0 };
    if (httpd_req_get_hdr_value_str(req, "X-Drizzle-Cle", fournie, sizeof fournie) != ESP_OK) {
        return false;
    }
    /* Comparaison a temps constant : une comparaison ordinaire laisse deviner
       le code caractere par caractere en mesurant le temps de reponse. */
    return auth_hex_egal(secrets_admin_cle(), fournie);
}

/* Rappel du refus, pour ne pas ecrire le meme bloc dans chaque route. */
static esp_err_t refuser_ecriture(httpd_req_t *req)
{
    ESP_LOGW(TAG, "ecriture refusee : code d'administration absent ou faux");
    return repondre_erreur(req, "401 Unauthorized", "code d'administration");
}

/* Definie plus bas, apres page_index qui l'utilise. */
static size_t taille_embarquee(const uint8_t *debut, const uint8_t *fin);

static esp_err_t page_index(httpd_req_t *req)
{
    size_t taille = taille_embarquee(prov_page_debut, prov_page_fin);
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    /* Pas de cache : l'interface change a chaque mise a jour du firmware,
       et un navigateur qui garde l'ancienne version ferait croire a un bug. */
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, (const char *)prov_page_debut, taille);
}

/* Taille reelle d'un fichier embarque par EMBED_TXTFILES.
 *
 * EMBED_TXTFILES ajoute un octet NUL de terminaison. Le servir tel quel casse
 * le fichier cote client : une page HTML le tolere, un script NON -- le
 * navigateur refuse d'analyser le fichier et ne definit aucune fonction. La page
 * s'affiche alors sans jamais repondre, sans message. */
static size_t taille_embarquee(const uint8_t *debut, const uint8_t *fin)
{
    size_t taille = (size_t)(fin - debut);
    while (taille > 0 && debut[taille - 1] == 0) {
        taille--;
    }
    return taille;
}

/* GET /app.js — le script de la page, embarque a part.
 *
 * Il est servi sans cache long : le script suit le firmware, donc une page
 * gardee par le navigateur piloterait du code qui n'existe plus apres une mise
 * a jour. Un `no-cache` laisse quand meme le navigateur revalider (304) plutot
 * que retransferer 26 Ko a chaque affichage.
 */
static esp_err_t page_script(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/javascript; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
    return httpd_resp_send(req, (const char *)app_js_debut,
                           taille_embarquee(app_js_debut, app_js_fin));
}

/* ---------------------------------------------------------------- */
/* API                                                               */
/* ---------------------------------------------------------------- */

/* Etat du boitier : mises a jour et verrou d'arrosage, en UN seul endroit.
 *
 * Ces champs apparaissaient dans deux reponses (/api/etat et /api/reglages),
 * ecrits independamment. C'est exactement comme ca que j'ai modifie la
 * mauvaise reponse en croyant modifier l'autre, et perdu une heure a reflasher
 * pour rien. Une seule fonction, deux appelants, et l'oubli devient impossible.
 *
 * Ecrit, sans accolade de document :
 *   "maj":{...},"arrosage":{"verrouille":...,"raison":"..."}
 *
 * @return nombre d'octets ecrits (comme snprintf), 0 si ca ne tient pas
 */
static int boitier_json(char *dest, size_t taille)
{
    const char *dispo = maj_version_disponible();
    char dispo_json[32];
    if (dispo != NULL) {
        snprintf(dispo_json, sizeof(dispo_json), "\"%s\"", dispo);
    } else {
        /* null et « a jour » ne veulent pas dire la meme chose : l'interface
           doit pouvoir distinguer « aucune release » de « rien de neuf ». */
        snprintf(dispo_json, sizeof(dispo_json), "null");
    }

    /* Le message d'erreur d'installation peut venir d'une bibliotheque et
       contenir n'importe quoi ; la raison du verrou, elle, est interne mais
       passe par le meme chemin pour que personne n'ait a y penser. */
    char erreur_json[128];
    char raison_json[96];
    json_echapper(maj_erreur_installation(), erreur_json, sizeof erreur_json);
    json_echapper(maj_verrou_raison(), raison_json, sizeof raison_json);

    int n = snprintf(dest, taille,
                     "\"maj\":{\"auto\":%s,\"jours\":%u,\"heure\":%u,"
                     "\"verifie_s\":%lld,\"dispo\":%s,\"distante\":\"%s\","
                     "\"installation\":{\"en_cours\":%s,\"erreur\":\"%s\"}},"
                     "\"arrosage\":{\"verrouille\":%s,\"raison\":\"%s\"}",
                     reglages_maj_auto() ? "true" : "false",
                     (unsigned)reglages_maj_jours(),
                     (unsigned)reglages_maj_heure(),
                     (long long)maj_derniere_verification_s(),
                     dispo_json,
                     maj_version_distante(),
                     maj_installation_en_cours() ? "true" : "false",
                     erreur_json,
                     maj_arrosage_verrouille() ? "true" : "false",
                     raison_json);
    if (n <= 0 || n >= (int)taille) {
        return 0;
    }
    return n;
}

static esp_err_t api_etat(httpd_req_t *req)
{
    /* Instantane sous verrou, puis serialisation hors verrou : tenir le verrou
       pendant l'ecriture reseau bloquerait les mises a jour MQTT. */
    pot_t copie[MAX_POTS];
    int nb;
    if (xSemaphoreTake(s_verrou, pdMS_TO_TICKS(200)) != pdTRUE) {
        httpd_resp_set_status(req, "503 Service Unavailable");
        return httpd_resp_sendstr(req, "{\"erreur\":\"verrou occupe\"}");
    }
    memcpy(copie, s_pots, sizeof(pot_t) * (size_t)s_nb_pots);
    nb = s_nb_pots;
    xSemaphoreGive(s_verrou);

    /* 8 pots x ~210 octets (nom, mesures, dates) + la queue version/maj :
       1024 debordait des le 5e pot et tronquait le JSON. */
    char json[2048];
    int p = snprintf(json, sizeof(json), "{\"pots\":[");
    int64_t maintenant = esp_timer_get_time() / 1000;

    for (int i = 0; i < nb && p < (int)sizeof(json) - 160; i++) {
        if (i > 0) {
            p += snprintf(json + p, sizeof(json) - p, ",");
        }
        /* Silence tolere avant de declarer un pot muet.
         *
         * Un pot reveille toutes les 5 minutes et dort entre-temps : 60 s de
         * silence est son etat NORMAL, pas une panne. On tolere trois reveils
         * manques (15 min) -- assez pour absorber un redemarrage de box ou une
         * tache lente, assez court pour que « muet » veuille encore dire quelque
         * chose.
         *
         * Couplage assume : cette valeur suit REVEIL_S du firmware du noeud. Le
         * jour ou l'intervalle devient reglable par pot, il faudra que le pot
         * l'annonce dans sa mesure plutot que de le deviner ici. */
        bool muet = (maintenant - copie[i].vu_ms) > POT_SILENCE_MAX_MS;
        const char *act = copie[i].action == ACTION_ARROSER ? "arrose"
                        : copie[i].action == ACTION_SKIP_MAJ ? "skip" : "rien";
        /* Age en secondes : c'est la donnee qui reste juste meme sans heure
           absolue. L'epoch est la pour l'affichage, pas pour le calcul. */
        int64_t age_s = (maintenant - copie[i].vu_ms) / 1000;
        int64_t en_ligne_s = (maintenant - copie[i].premiere_vue_ms) / 1000;
        /* Nom et etiquette passent par l'echappeur : ils viennent du pot et du
           catalogue, donc d'ailleurs. Un guillemet la-dedans rendrait la
           reponse entiere invalide, et l'interface n'afficherait plus RIEN. */
        char nom_json[64];
        char etiquette_json[96];
        json_echapper(copie[i].nom, nom_json, sizeof nom_json);
        json_echapper(copie[i].etiquette, etiquette_json, sizeof etiquette_json);
        p += snprintf(json + p, sizeof(json) - p,
                      "{\"nom\":\"%s\",\"humidite\":%d,\"brut\":%d,"
                      "\"humidite_lissee\":%d,\"arrosage\":%s,\"muet\":%s,"
                      "\"sonde_hs\":%s,\"espece_id\":%d,"
                      "\"espece_nom\":\"%s\",\"action\":\"%s\","
                      "\"age_s\":%lld,\"epoch_ms\":%lld,\"en_ligne_s\":%lld}",
                      nom_json, copie[i].humidite, copie[i].brut,
                      copie[i].humidite_lissee,
                      copie[i].arrosage ? "true" : "false",
                      muet ? "true" : "false",
                      copie[i].sonde_hs ? "true" : "false",
                      copie[i].configure ? (int)copie[i].cfg.espece_id : -1,
                      etiquette_json,
                      act,
                      (long long)(age_s < 0 ? 0 : age_s),
                      (long long)copie[i].vu_epoch_ms,
                      (long long)(en_ligne_s < 0 ? 0 : en_ligne_s));
    }
    /* Version installee, puis l'etat du boitier emis par la fonction commune :
       l'interface peut dire « une mise a jour existe » sans interroger le
       reseau elle-meme, et les deux reponses ne peuvent plus diverger. */
    int q = snprintf(json + p, sizeof(json) - p, "],\"version\":\"%s\",",
                     ARROSAGE_VERSION);
    if (q > 0 && q < (int)(sizeof(json) - p)) {
        p += q;
        int r = boitier_json(json + p, sizeof(json) - p);
        if (r > 0) {
            p += r;
        }
    }
    snprintf(json + p, sizeof(json) - p, "}");

    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, json);
}

static esp_err_t rediriger_vers_page(httpd_req_t *req)
{
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", "/");
    return httpd_resp_send(req, NULL, 0);
}

/* Recherche dans le catalogue. Le client tape un mot, on lui renvoie les
   correspondances : il n'a pas a parcourir une liste de 400 noms.

   GET /api/especes?q=<texte>                                                     */
static esp_err_t api_especes(httpd_req_t *req)
{

    /* Le texte cherche vient de l'URL : borne et nettoye avant usage. Les
       guillemets et antislashs casseraient le JSON de reponse. */
    char query[192] = { 0 };   /* vide si l'URL n'a pas de requete */
    char q[64] = { 0 };
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK) {
        if (httpd_query_key_value(query, "q", q, sizeof(q)) != ESP_OK) {
            q[0] = '\0';
        }
    }

    /* STATIQUE, pas sur la pile : la pile de la tache HTTP fait 6144 octets,
       et un tableau local de la meme taille la fait deborder sans message --
       la reponse part alors en timeout silencieux. */
    static char json[6144];
    static index_resultat_t res[40];

    /* Plus de catalogue dans le boitier : la recherche interroge l'index en
       ligne, un morceau par lettre. C'est ce qui permet a un catalogue de
       10 000 especes de tenir dans 216 Ko de RAM -- on ne garde que la lettre
       demandee, et elle est jetee au suivant. */
    char forc[4] = { 0 };
    if (httpd_query_key_value(query, "maj", forc, sizeof(forc)) == ESP_OK &&
        forc[0] == '1') {
        index_invalider();
    }

    uint32_t version = 0;
    uint16_t total = 0;
    (void)index_info(&version, &total);

    size_t n = (q[0] != '\0') ? index_chercher(q, res, 40) : 0;

    int p = snprintf(json, sizeof(json),
                     "{\"version\":%u,\"origine\":\"%s\",\"total\":%u,"
                     "\"maj\":false,\"hors_ligne\":%s,\"especes\":[",
                     (unsigned)version, "en ligne", (unsigned)total,
                     index_hors_ligne() ? "true" : "false");

    for (size_t i = 0; i < n && p < (int)sizeof(json) - 200; i++) {
        /* Le profil se lit dans la fiche, pas dans l'index : annoncer un
           profil au hasard serait pire que de n'en annoncer aucun. */
        p += snprintf(json + p, sizeof(json) - p,
                      "%s{\"id\":%u,\"nom\":\"%s\",\"libelle\":\"%s\",\"profil\":\"\"}",
                      i == 0 ? "" : ",", (unsigned)res[i].id, res[i].nom,
                      res[i].libelle);
    }
    snprintf(json + p, sizeof(json) - p, "]}");

    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, json);
}

/* Fiche complete d'une espece, pour le pot qui l'utilise.

   GET /api/espece?id=<n>                                                         */
static esp_err_t api_espece_fiche(httpd_req_t *req)
{

    char query[64];
    char id_txt[8] = { 0 };
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK ||
        httpd_query_key_value(query, "id", id_txt, sizeof(id_txt)) != ESP_OK) {
        return repondre_erreur(req, "400 Bad Request", "parametres");
    }

    int id = atoi(id_txt);

    /* La fiche est servie TELLE QUE publiee : le boitier ne garde plus aucun
       catalogue, il ne peut donc pas la reconstruire. Passer le JSON brut
       evite aussi d'inventer un champ quand le catalogue en gagne un. */
    static char fiche[2048];
    esp_err_t err = index_fiche_brute((uint16_t)id, fiche, sizeof fiche);
    if (err == ESP_ERR_NOT_FOUND) {
        return repondre_erreur(req, "404 Not Found", "espece inconnue");
    }
    if (err != ESP_OK) {
        /* Hors ligne : le dire clairement. Une carte sans fiche reste
           utilisable, une carte qui pretend que l'espece n'existe pas ferait
           croire a une erreur de saisie. */
        return repondre_erreur(req, "503 Service Unavailable", "hors ligne");
    }

    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, fiche);
}

/* Affecte une espece a un pot. C'est la SEULE action que le client doit faire :
   l'espece determine les seuils, le reste est automatique.

   POST /api/espece?pot=<nom>&id=<n>                                              */
/* POST /appairage  {"pot":"Drizzle-XXXXXX"}
 *
 * Un pot neuf (aucun mot de passe) demande ses identifiants MQTT. Le maitre ne
 * repond QUE si sa fenetre d'appairage est ouverte, c'est-a-dire si quelqu'un
 * vient d'appuyer 3 s sur son bouton. Sans cette condition, ce serait un
 * distributeur de secrets ouvert a tout le reseau.
 *
 * Aucune autorisation ici, et c'est voulu : un pot neuf n'a aucun secret,
 * il n'en aura jamais. Le geste physique sur les deux boutons EST
 * l'authentification.
 *
 * Reponse : {"mdp":"...","utilisateur":"..."} ou 403 si la fenetre est fermee.
 * Le refus ne dit pas si le maitre est configure, pour ne rien apprendre a un
 * inconnu qui balaierait le reseau. */
static esp_err_t api_appairage(httpd_req_t *req)
{
    if (!appairage_fenetre_ouverte()) {
        ESP_LOGW(TAG, "appairage refuse : fenetre fermee");
        /* Rouge mais discret : le refus est volontairement muet pour le pot,
           pas pour l'utilisateur qui vient d'appuyer sur les deux boutons. */
        led_etat_bref(LED_APPAIRAGE_ECHEC, LED_APPAIRAGE);
        return repondre_erreur(req, "403 Forbidden", "fenetre fermee");
    }

    char corps[96];
    int recu = req->content_len;
    if (recu <= 0 || recu >= (int)sizeof(corps)) {
        return repondre_erreur(req, "400 Bad Request", "corps");
    }
    if (httpd_req_recv(req, corps, (size_t)recu) != recu) {
        return repondre_erreur(req, "400 Bad Request", "corps");
    }
    corps[recu] = '\0';

    /* On ne valide pas le nom en profondeur : il ne sert qu'a tracer QUEL pot
       s'est apparie. Il n'influence aucun chemin de fichier ni aucune
       decision, donc une valeur fantaisiste ne peut rien casser. */
    static char reponse[160];
    int n = snprintf(reponse, sizeof(reponse),
                     "{\"ok\":true,\"mdp\":\"%s\",\"utilisateur\":\"%s\"}",
                     secrets_mqtt_passe(), secrets_mqtt_utilisateur());
    if (n <= 0 || n >= (int)sizeof(reponse)) {
        return repondre_erreur(req, "500 Internal Server Error", "reponse");
    }

    {
        /* Le nom est deja dans le corps de la requete : on le relit pour que
           le journal dise QUEL pot a ete apparie, pas « un pot ». */
        cJSON *j = cJSON_Parse(corps);
        cJSON *nom = j ? cJSON_GetObjectItem(j, "pot") : NULL;
        journal_noter("%s appaire", cJSON_IsString(nom) ? nom->valuestring : "pot");
        cJSON_Delete(j);
    }

    ESP_LOGW(TAG, "pot apparie (fenetre ouverte, %d s restantes)",
             appairage_secondes_restantes());
    /* Vert, puis retour au bleu : la fenetre reste ouverte pour les autres
       pots, et l'utilisateur doit pouvoir le voir. */
    led_etat_bref(LED_APPAIRAGE_OK, LED_RESEAU_OK);
    return httpd_resp_sendstr(req, reponse);
}

static esp_err_t api_espece(httpd_req_t *req)
{
    /* POST : c'est une ecriture (choisir l'espece d'un pot), donc protegee. */
    if (!ecriture_autorisee(req)) {
        return refuser_ecriture(req);
    }

    char query[160];
    char pot[40] = { 0 };
    char id_txt[8] = { 0 };
    char cle[40] = { 0 };   /* nom stable de l'espece, ex. "basilic" */
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK) {
        return repondre_erreur(req, "400 Bad Request", "requete");
    }
    if (httpd_query_key_value(query, "pot", pot, sizeof(pot)) != ESP_OK) {
        return repondre_erreur(req, "400 Bad Request", "parametres");
    }
    bool a_id  = (httpd_query_key_value(query, "id", id_txt, sizeof(id_txt)) == ESP_OK);
    /* Le nom ne sert qu'a l'etiquette du pot : sa presence n'est pas exigee,
       mais la lecture est faite ici pour que `cle` soit rempli. */
    (void)httpd_query_key_value(query, "nom", cle, sizeof(cle));

    int id = -1;
    /* Le nom stable prime sur l'id : entre l'affichage de la liste et le clic
       sur "Ajouter", le catalogue a pu etre retelecharge et renumerote ses
       ids. Un id perime designerait alors une AUTRE plante, avec d'autres
       seuils -- exactement le genre d'erreur qui noie une plante. */
    /* Plus de table locale a interroger : c'est l'id qui vient de la fiche
       affichee, et le nom ne sert qu'a l'etiquette du pot. */
    if (a_id) {
        id = atoi(id_txt);
    }
    if (id < 0) {
        return repondre_erreur(req, "404 Not Found", "espece inconnue");
    }
    const char *nom_espece = NULL;
    const char *libelle = NULL;
    uint16_t a = 0, b = 0;
    char libelle_index[40] = { 0 };   /* = etiquette du pot : pas de copie tronquee */
    char profil_index[16] = { 0 };

    /* La fiche est telechargee maintenant, puis ses seuils sont copies dans le
       pot. Une fois rangee, plus aucun acces reseau n'est necessaire : la
       plante ne depend pas de GitHub pour survivre. */
    esp_err_t ferr = index_fiche((uint16_t)id, &a, &b,
                                 libelle_index, sizeof libelle_index,
                                 profil_index, sizeof profil_index);
    if (ferr != ESP_OK) {
        /* Sans reseau, un seul profil reste possible : celui de secours. Il
           n'a pas de fiche, il est ecrit ici -- c'est le dos de la main, pas
           une espece du catalogue. */
        index_secours(&a, &b, libelle_index, sizeof libelle_index);
        ESP_LOGW(TAG, "fiche %d indisponible (%s) : profil de secours", id,
                 esp_err_to_name(ferr));
    }
    libelle = libelle_index;
    nom_espece = (cle[0] != '\0') ? cle : "generique";

    if (s_verrou == NULL ||
        xSemaphoreTake(s_verrou, pdMS_TO_TICKS(200)) != pdTRUE) {
        return repondre_erreur(req, "503 Service Unavailable", "verrou occupe");
    }

    pot_t *p_pot = NULL;
    for (int i = 0; i < s_nb_pots; i++) {
        if (strcmp(s_pots[i].nom, pot) == 0) {
            p_pot = &s_pots[i];
            break;
        }
    }
    if (p_pot == NULL) {
        /* On ne cree pas de pot a la volee : ce serait accepter n'importe quel
           nom envoye par un navigateur. Un pot n'existe que s'il a parle. */
        xSemaphoreGive(s_verrou);
        return repondre_erreur(req, "404 Not Found", "pot inconnu");
    }

    /* Les seuils sont COPTES dans le pot, pas relus depuis le catalogue plus
       tard : c'est ce qui rend l'arrosage independant d'un fichier
       telechargeable, et donc d'une purge du catalogue. */
    pot_config_t cfg = { 0 };
    cfg.espece_id = (uint16_t)id;
    cfg.seuil_arrosage = a;
    cfg.seuil_arret = b;
    cfg.intervalle_reveil_s = CONFIG_INTERVALLE_DEFAUT_S;
    if (config_valider(&cfg) != ESP_OK) {
        xSemaphoreGive(s_verrou);
        return repondre_erreur(req, "422 Unprocessable Entity", "seuils incoherents");
    }

    p_pot->cfg = cfg;
    p_pot->configure = true;
    /* Recalcul immediat : sans ca, l'interface afficherait l'ancienne decision
       jusqu'a la mesure suivante, et l'utilisateur croirait que rien n'a pris. */
    /* La decision se prend sur la moyenne, pas sur l'instantane. */
    p_pot->action = action_pour(p_pot);
    char nom_pour_nvs[sizeof(p_pot->nom)];
    memcpy(nom_pour_nvs, p_pot->nom, sizeof(nom_pour_nvs));
    char etiquette[sizeof(p_pot->etiquette)] = { 0 };
    if (libelle != NULL) {
        snprintf(etiquette, sizeof(etiquette), "%s", libelle);
    }
    memcpy(p_pot->etiquette, etiquette, sizeof(p_pot->etiquette));

    xSemaphoreGive(s_verrou);

    /* Hors verrou : l'ecriture NVS prend des millisecondes et bloquerait les
       mesures MQTT qui arrivent en parallele. */
    esp_err_t perr = pots_enregistrer(nom_pour_nvs, &cfg, etiquette);
    if (perr != ESP_OK) {
        /* Le choix est actif en RAM mais ne survivra pas a une coupure : il
           faut le dire, sinon l'utilisateur croira sa plante enregistree. */
        ESP_LOGE(TAG, "pot %s : enregistrement NVS echoue : %s",
                 nom_pour_nvs, esp_err_to_name(perr));
                return repondre_erreur(req, "500 Internal Server Error", "non enregistre");
    }

    journal_noter("%s : espece %s (arrosage <%u%%, arret >%u%%)",
                  pot, nom_espece, (unsigned)a, (unsigned)b);
    ESP_LOGI(TAG, "pot %s : espece %s (arrosage <%u, arret >%u)",
             pot, nom_espece, (unsigned)a, (unsigned)b);

    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

/*
 * GET  /api/reglages  -> etat complet des reglages
 * POST /api/reglages?maj_auto=1&action=maj
 *
 * Les seuls reglages que l'utilisateur peut changer depuis l'interface. Ce
 * n'est pas une page de configuration technique : chaque reglage ici repond a
 * une question que se pose quelqu'un devant le boitier (« est-ce qu'il se met
 * a jour tout seul ? », « comment j'ajoute un pot ? »).
 *
 * POST accepte :
 *   maj_auto=0|1        interrupteur de mise a jour automatique
 *   action=maj          verification immediate, sans attendre l'heure
 *   action=appairage    ouvre la fenetre d'appairage 120 s
 *   action=portail      rouvre le portail Wi-Fi au prochain demarrage
 *   action=catalogue    retente le telechargement du catalogue
 *
 * La reponse est TOUJOURS l'etat complet : l'interface n'a pas a recoller
 * deux reponses contradictoires pour afficher un interrupteur. Deux appels
 * concurrents (un telephone, un PC) ne peuvent donc pas se contredire
 * durablement.
 */
static esp_err_t reglages_envoyer(httpd_req_t *req, const char *message)
{
    uint32_t version_catalogue = 0;
    uint16_t total_catalogue = 0;
    bool catalogue_connu = index_info(&version_catalogue, &total_catalogue);

    const char *ip = wifi_sta_ip();
    const char *ssid = wifi_sta_ssid();
    if (ip == NULL) {
        ip = "";
    }
    if (ssid == NULL) {
        ssid = "";
    }

    char tampon[768];
    int n = snprintf(tampon, sizeof tampon,
                     "{\"version\":\"%s\",\"uptime_s\":%lld,",
                     ARROSAGE_VERSION,
                     (long long)(esp_timer_get_time() / 1000000));
    if (n <= 0 || n >= (int)sizeof tampon) {
        return repondre_erreur(req, "500 Internal Server Error", "reponse");
    }

    /* Etat du boitier (mises a jour + verrou d'arrosage) : la MEME fonction que
       /api/etat. Deux endroits qui ecrivent les memes champs, c'est un champ
       qui finit par n'exister que dans une des deux reponses. */
    int q = boitier_json(tampon + n, sizeof(tampon) - (size_t)n);
    if (q <= 0) {
        return repondre_erreur(req, "500 Internal Server Error", "reponse");
    }
    n += q;

    q = snprintf(tampon + n, sizeof(tampon) - (size_t)n,
                 ",\"catalogue\":{\"version\":%u,\"origine\":\"%s\",\"total\":%u,"
                 "\"en_ligne\":%s},"
                 "\"appairage\":{\"restant_s\":%d},"
                 "\"reseau\":{\"ip\":\"%s\",\"ssid\":\"%s\"},"
                 "\"message\":\"%s\"}",
                 (unsigned)version_catalogue,
                 "en ligne",
                 (unsigned)total_catalogue,
                 catalogue_connu ? "true" : "false",
                 appairage_fenetre_ouverte() ? appairage_secondes_restantes() : 0,
                 ip, ssid,
                 message ? message : "");
    if (q <= 0 || q >= (int)(sizeof(tampon) - (size_t)n)) {
        return repondre_erreur(req, "500 Internal Server Error", "reponse");
    }

    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, tampon);
}

/* GET /api/journal — les dernieres lignes, de la plus recente a la plus vieille.
 *
 * Envoyees par morceaux : trente-deux entrees dans un tampon fixe obligeraient
 * a reserver 3 Ko en permanence dans la pile du serveur pour une page qu'on
 * ouvre rarement. */
static esp_err_t api_journal(httpd_req_t *req)
{
    journal_entree_t entrees[JOURNAL_ENTREES];
    size_t n = journal_lire(entrees, JOURNAL_ENTREES);

    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr_chunk(req, "{\"entrees\":[");
    for (size_t i = 0; i < n; i++) {
        char quand[24] = "";
        if (entrees[i].epoch_s > 0) {
            time_t t = (time_t)entrees[i].epoch_s;
            struct tm tm;
            localtime_r(&t, &tm);
            snprintf(quand, sizeof quand, "%02d/%02d %02d:%02d",
                     tm.tm_mday, tm.tm_mon + 1, tm.tm_hour, tm.tm_min);
        }
        char texte_json[160];
        json_echapper(entrees[i].texte, texte_json, sizeof texte_json);
        char ligne[224];
        int l = snprintf(ligne, sizeof ligne,
                         "%s{\"quand\":\"%s\",\"texte\":\"%s\"}",
                         i ? "," : "", quand, texte_json);
        if (l <= 0 || l >= (int)sizeof ligne) {
            continue;
        }
        httpd_resp_sendstr_chunk(req, ligne);
    }
    httpd_resp_sendstr_chunk(req, "]}");
    return httpd_resp_send_chunk(req, NULL, 0);
}

/* POST /api/admin — revele ou remplace le code d'administration.
 *
 * POURQUOI ICI ET PAS DANS LE JOURNAL
 * La regle du projet est de ne jamais journaliser un secret : un journal se copie,
 * se colle dans un rapport de bug, et finit sur un forum. Le code n'existe donc
 * nulle part en clair sauf ici, pendant deux minutes, apres un appui long sur le
 * bouton du boitier.
 *
 * LE GESTE PHYSIQUE EST L'AUTHENTIFICATION
 * Meme principe que l'appairage : etre sur le reseau ne prouve rien, appuyer sur
 * le bouton prouve qu'on a le boitier sous la main. C'est ce qui empeche un
 * voisin -- ou un objet connecte compromis -- de recuperer le code.
 *
 * Sans parametre : renvoie le code actuel. Avec ?cle=... : le remplace.
 */
static esp_err_t api_admin(httpd_req_t *req)
{
    if (req->method != HTTP_POST) {
        return repondre_erreur(req, "405 Method Not Allowed", "methode");
    }
    if (!appairage_fenetre_ouverte()) {
        /* Message volontairement utile : sans lui, l'utilisateur croit a une
           panne alors qu'il manque juste le geste. */
        return repondre_erreur(req, "403 Forbidden",
                               "appui long sur le bouton du maitre d'abord");
    }

    char query[128] = { 0 };
    char nouvelle[SECRETS_LONGUEUR + 1] = { 0 };

    if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK &&
        httpd_query_key_value(query, "cle", nouvelle, sizeof(nouvelle)) == ESP_OK) {
        if (secrets_admin_definir(nouvelle) != ESP_OK) {
            return repondre_erreur(req, "422 Unprocessable Entity",
                                   "code trop court (8 caracteres minimum)");
        }
        journal_noter("code d'administration change");
    }

    const char *cle = secrets_admin_cle();
    if (cle == NULL) {
        return repondre_erreur(req, "500 Internal Server Error", "code absent");
    }

    char corps[128];
    char cle_json[SECRETS_LONGUEUR * 2];
    json_echapper(cle, cle_json, sizeof cle_json);
    int n = snprintf(corps, sizeof corps, "{\"ok\":true,\"cle\":\"%s\"}", cle_json);
    if (n <= 0 || n >= (int)sizeof corps) {
        return repondre_erreur(req, "500 Internal Server Error", "reponse");
    }
    httpd_resp_set_type(req, "application/json");
    /* no-store : un code d'administration n'a rien a faire dans le cache d'un
       navigateur ou d'un intermediaire. */
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_sendstr(req, corps);
}

static esp_err_t api_reglages(httpd_req_t *req)
{
    char query[96] = { 0 };
    const char *message = "";

    /* Tout POST sur cette route change quelque chose : reglage, verification
       de mise a jour, installation, ouverture de la fenetre d'appairage. */
    if (req->method == HTTP_POST && !ecriture_autorisee(req)) {
        return refuser_ecriture(req);
    }

    if (req->method == HTTP_POST &&
        httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK &&
        query[0] != '\0') {

        char valeur[16];

        if (httpd_query_key_value(query, "maj_auto", valeur, sizeof(valeur)) == ESP_OK) {
            esp_err_t err = reglages_definir_maj_auto(valeur[0] == '1');
            if (err != ESP_OK) {
                return repondre_erreur(req, "500 Internal Server Error", "non enregistre");
            }
            message = (valeur[0] == '1')
                        ? "verification automatique activee"
                        : "verification automatique desactivee";
        }

        /* Jours et heure arrivent ensemble : deux champs qui doivent rester
           coherents (un masque vide avec une heure n'a pas de sens). */
        if (httpd_query_key_value(query, "maj_jours", valeur, sizeof(valeur)) == ESP_OK) {
            int masque = atoi(valeur);
            if (masque < 0 || masque > 0x7F ||
                reglages_definir_maj_jours((uint8_t)masque) != ESP_OK) {
                    return repondre_erreur(req, "400 Bad Request", "jours");
            }
            message = (masque == 0)
                        ? "aucun jour coche : plus aucune verification automatique"
                        : "jours de verification enregistres";
        }

        if (httpd_query_key_value(query, "maj_heure", valeur, sizeof(valeur)) == ESP_OK) {
            int heure = atoi(valeur);
            if (heure < 0 || heure > 23 ||
                reglages_definir_maj_heure((uint8_t)heure) != ESP_OK) {
                    return repondre_erreur(req, "400 Bad Request", "heure");
            }
            message = "heure de verification enregistree";
        }

        if (httpd_query_key_value(query, "action", valeur, sizeof(valeur)) == ESP_OK) {
            if (strcmp(valeur, "maj") == 0) {
                maj_verifier_maintenant();
                message = "verification demandee";
            } else if (strcmp(valeur, "maj_debut") == 0) {
                /* Premier geste d'une installation : on coupe l'arrosage AVANT
                   de toucher a la flash. Ces deux routes sont les points
                   d'accroche que le code d'installation appellera ; les
                   exposer permet de les eprouver sans attendre une vraie
                   release. */
                maj_verrouiller_arrosage(true, "mise a jour en cours");
                recalculer_actions();
                message = "arrosage suspendu : mise a jour";
            } else if (strcmp(valeur, "maj_fin") == 0) {
                maj_verrouiller_arrosage(false, NULL);
                recalculer_actions();
                message = "arrosage rendu";
            } else if (strcmp(valeur, "maj_installer") == 0) {
                /* L'installation pose elle-meme le verrou d'arrosage, avant le
                   premier octet telecharge. On recalcule tout de suite pour que
                   l'interface montre les pots suspendus sans attendre la
                   prochaine mesure. */
                esp_err_t e = maj_installer_demarrer();
                if (e == ESP_OK) {
                    recalculer_actions();
                    message = "installation lancee : l'arrosage est suspendu";
                } else if (e == ESP_ERR_INVALID_STATE) {
                    return repondre_erreur(req, "409 Conflict", "aucune version ou installation deja en cours");
                } else {
                    return repondre_erreur(req, "500 Internal Server Error", "tache non creee");
                }
            } else if (strcmp(valeur, "appairage") == 0) {
                appairage_ouvrir_fenetre();
                message = "fenetre ouverte 120 s : appuyez 3 s sur le bouton du pot";
            } else if (strcmp(valeur, "portail") == 0) {
                /* Ne coupe pas le Wi-Fi dans le dos d'une requete en cours :
                   le portail s'ouvrira au demarrage suivant. */
                prov_forcer_portail();
                message = "le portail Wi-Fi s'ouvrira au prochain demarrage";
            } else if (strcmp(valeur, "catalogue") == 0) {
                /* Plus rien a telecharger d'avance : l'index est lu a la
                   demande. On jette le cache pour forcer la relecture de la
                   version et du nombre d'especes. */
                index_invalider();
                message = "cache du catalogue vide : il sera relu a la prochaine recherche";
            } else {
                return repondre_erreur(req, "400 Bad Request", "action");
            }
        }
    }

    return reglages_envoyer(req, message);
}

esp_err_t http_demarrer(void)
{
    if (s_verrou == NULL) {
        s_verrou = xSemaphoreCreateMutex();
        if (s_verrou == NULL) {
            return ESP_ERR_NO_MEM;
        }
    }

    /* Les pots enregistres existent meme s'ils n'ont pas encore parle depuis
       ce demarrage : l'utilisateur doit retrouver ses plantes en ouvrant la
       page, avec ou sans mesure recente. */
    for (int i = 0; i < pots_nombre(); i++) {
        const char *nom = pots_nom(i);
        const pot_config_t *pc = pots_config(i);
        if (nom == NULL || pc == NULL || s_nb_pots >= MAX_POTS) {
            continue;
        }
        if (trouver_ou_creer(nom) == NULL) {
            continue;
        }
        pot_t *p = &s_pots[s_nb_pots - 1];
        if (strcmp(p->nom, nom) != 0) {
            continue;
        }
        p->cfg = *pc;
        p->configure = true;
        pots_etiquette(nom, p->etiquette, sizeof(p->etiquette));
    }

    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    /* 10 etait trop court depuis l'ajout de /app.js et /api/admin : au-dela du
       plafond, httpd_register_uri_handler echoue et la route n'existe pas. Le
       serveur repond alors « Nothing matches the given URI » -- un 404 qui
       ressemble a une faute de frappe dans l'URL. 20 laisse de la marge pour
       les routes a venir (OTA des pots, historique). */
    cfg.max_uri_handlers = 20;
    /* Pile modeste : les reponses sont courtes et construites sur le tas. */
    cfg.stack_size = 6144;
    /* Le serveur web, le broker MQTT et les clients du broker partagent le
       meme pool de sockets. Sept connexions HTTP laissees ouvertes par un
       navigateur suffisaient a epuiser les dix sockets du systeme : le boitier
       repondait alors "system socket count has been exceeded" et l'interface
       affichait des tirets a la place des mesures. On borne le serveur a cinq
       et on purge la plus ancienne connexion inactive quand c'est plein. */
    cfg.max_open_sockets = 5;
    cfg.lru_purge_enable = true;

    httpd_handle_t srv = NULL;
    esp_err_t err = httpd_start(&srv, &cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "httpd_start : %s", esp_err_to_name(err));
        return err;
    }

    static const httpd_uri_t routes[] = {
        { .uri = "/",            .method = HTTP_GET,  .handler = page_index },
        { .uri = "/app.js",      .method = HTTP_GET,  .handler = page_script },
        { .uri = "/api/etat",    .method = HTTP_GET,  .handler = api_etat },
        { .uri = "/api/especes", .method = HTTP_GET,  .handler = api_especes },
        { .uri = "/api/espece",  .method = HTTP_GET,  .handler = api_espece_fiche },
        { .uri = "/api/espece",  .method = HTTP_POST, .handler = api_espece },
        { .uri = "/api/journal",  .method = HTTP_GET,  .handler = api_journal },
        { .uri = "/api/reglages", .method = HTTP_GET,  .handler = api_reglages },
        { .uri = "/api/reglages", .method = HTTP_POST, .handler = api_reglages },
        { .uri = "/appairage",    .method = HTTP_POST, .handler = api_appairage },
        { .uri = "/api/admin",    .method = HTTP_POST, .handler = api_admin },
        /* Toute autre route ramene a la page : un telephone qui tape une URL
           au hasard doit tomber sur l'interface, pas sur une erreur. */
        { .uri = "/favicon.ico", .method = HTTP_GET,  .handler = rediriger_vers_page },
    };
    for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); i++) {
        /* Le retour etait ignore. httpd a un plafond de routes
           (CONFIG_HTTPD_MAX_URI_HANDLERS, 8 par defaut) : au-dela, l'appel
           echoue, la route n'existe pas, et le serveur repond un 404 qui
           ressemble a une faute de frappe dans l'URL. Une route absente doit
           se voir dans le journal, pas se deviner. */
        esp_err_t rerr = httpd_register_uri_handler(srv, &routes[i]);
        if (rerr != ESP_OK) {
            ESP_LOGE(TAG, "route %s non enregistree : %s",
                     routes[i].uri, esp_err_to_name(rerr));
            return rerr;
        }
    }

    ESP_LOGI(TAG, "interface web sur http://<ip-du-maitre>/");
    return ESP_OK;
}
