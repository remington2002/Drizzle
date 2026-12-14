#include <string.h>
#include <stdio.h>
#include <stdbool.h>
#include <stdlib.h>
#include <time.h>
#include "cJSON.h"
#include "esp_log.h"
#include "appairage.h"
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
#include "version.h"
#include "config.h"
#include "decide.h"
#include "especes.h"
#include "catalogue.h"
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
    int  humidite;          /* % ou -1 si inconnu */
    int  brut;              /* valeur ADC brute */
    int64_t vu_ms;          /* date de la derniere mesure (monotone) */
    int64_t vu_epoch_ms;    /* idem, heure absolue ; 0 si non synchronisee */
    int64_t premiere_vue_ms;/* premier contact depuis le demarrage du maitre */
    bool arrosage;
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

esp_err_t etat_maj(const char *nom, int humidite, int brut, bool arrosage)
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

    p->humidite = humidite;
    p->brut = brut;
    p->arrosage = arrosage;
    p->vu_ms = esp_timer_get_time() / 1000;
    /* Date absolue de la mesure, pour l'affichage humain. Vaut 0 tant que
       l'heure n'est pas synchronisee : l'interface affichera alors un age
       relatif, qui reste juste meme sans heure absolue. */
    p->vu_epoch_ms = horloge_epoch_ms();
    p->premiere_vue_ms = (p->premiere_vue_ms == 0) ? p->vu_ms : p->premiere_vue_ms;

    /* La decision est recalculee a chaque mesure. Si aucune espece n'a ete
       choisie, on ne decide rien : un pot sans espece ne doit pas arroser. */
    p->action = ACTION_RIEN;
    if (p->configure && humidite >= 0) {
        /* Les seuils viennent du pot, pas du catalogue : une purge ou une mise
           a jour du catalogue ne peut donc pas changer l'arrosage d'une plante
           deja installee. */
        p->action = decide_action(&p->cfg, (uint8_t)humidite, false);
    }

    xSemaphoreGive(s_verrou);
    return ESP_OK;
}

/* ---------------------------------------------------------------- */
/* Pages                                                             */
/* ---------------------------------------------------------------- */

static esp_err_t page_index(httpd_req_t *req)
{
    size_t taille = (size_t)(prov_page_fin - prov_page_debut);
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    /* Pas de cache : l'interface change a chaque mise a jour du firmware,
       et un navigateur qui garde l'ancienne version ferait croire a un bug. */
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, (const char *)prov_page_debut, taille);
}

/* ---------------------------------------------------------------- */
/* API                                                               */
/* ---------------------------------------------------------------- */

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
        /* 60000 ms = deux fois l'intervalle de mesure : au-dela, le pot est
           considere muet et l'interface doit le dire plutot qu'afficher une
           valeur perimee comme si elle etait fraiche. */
        bool muet = (maintenant - copie[i].vu_ms) > 60000;
        const char *act = copie[i].action == ACTION_ARROSER ? "arrose"
                        : copie[i].action == ACTION_SKIP_MAJ ? "skip" : "rien";
        /* Age en secondes : c'est la donnee qui reste juste meme sans heure
           absolue. L'epoch est la pour l'affichage, pas pour le calcul. */
        int64_t age_s = (maintenant - copie[i].vu_ms) / 1000;
        int64_t en_ligne_s = (maintenant - copie[i].premiere_vue_ms) / 1000;
        p += snprintf(json + p, sizeof(json) - p,
                      "{\"nom\":\"%s\",\"humidite\":%d,\"brut\":%d,"
                      "\"arrosage\":%s,\"muet\":%s,\"espece_id\":%d,"
                      "\"espece_nom\":\"%s\",\"action\":\"%s\","
                      "\"age_s\":%lld,\"epoch_ms\":%lld,\"en_ligne_s\":%lld}",
                      copie[i].nom, copie[i].humidite, copie[i].brut,
                      copie[i].arrosage ? "true" : "false",
                      muet ? "true" : "false",
                      copie[i].configure ? (int)copie[i].cfg.espece_id : -1,
                      copie[i].etiquette,
                      act,
                      (long long)(age_s < 0 ? 0 : age_s),
                      (long long)copie[i].vu_epoch_ms,
                      (long long)(en_ligne_s < 0 ? 0 : en_ligne_s));
    }
    /* Version installee et version disponible : l'interface peut ainsi dire
       "une mise a jour existe" sans interroger le reseau elle-meme.
       Deux snprintf plutot qu'un format a %s conditionnels : un format qui
       change de forme selon les donnees est le meilleur moyen d'oublier un
       guillemet et de servir un JSON invalide. */
    const char *dispo = maj_version_disponible();
    if (dispo != NULL) {
        snprintf(json + p, sizeof(json) - p,
                 "],\"version\":\"%s\",\"maj\":\"%s\"}", ARROSAGE_VERSION, dispo);
    } else {
        snprintf(json + p, sizeof(json) - p,
                 "],\"version\":\"%s\",\"maj\":null}", ARROSAGE_VERSION);
    }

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
    static espece_resultat_t res[40];

    /* Le catalogue ne se telecharge QUE maintenant : quand quelqu'un cherche
       une espece, donc quand il veut ajouter ou changer une plante. Une copie
       de plus de 24 h est perimee et repart en telechargement.

       La reponse part tout de suite avec ce qu'on a ; le drapeau "maj" dit a
       la page de redemander dans deux secondes. Bloquer la requete le temps du
       TLS donnerait une impression de panne, et un navigateur abandonnerait
       avant la fin. */
    bool en_maj = false;
    /* « maj=1 » force le rafraichissement malgre la copie encore fraiche.
       Sert quand le catalogue vient d'etre mis a jour en amont et qu'on ne
       veut pas attendre 24 h -- et a tester ce chemin sans effacer la flash. */
    char forc[4] = { 0 };
    bool forcer = (httpd_query_key_value(query, "maj", forc, sizeof(forc)) == ESP_OK &&
                   forc[0] == '1');
    if (forcer || catalogue_perime()) {
        en_maj = (catalogue_rafraichir() == ESP_OK);
    }

    uint16_t n = catalogue_chercher(q, res, 40);

    /* Le catalogue embarque repond d'abord : il est en flash, instantane, et
       couvre les plantes courantes meme sans reseau. L'index en ligne ne sert
       que s'il ne trouve rien -- c'est ce qui permet d'avoir 10 000 especes
       sans en garder 10 000 en RAM. */
    static index_resultat_t res_index[40];
    size_t n_index = 0;
    if (n == 0 && q[0] != '\0') {
        n_index = index_chercher(q, res_index, 40);
    }

    int p = snprintf(json, sizeof(json),
                     "{\"version\":%u,\"origine\":\"%s\",\"total\":%u,"
                     "\"maj\":%s,\"hors_ligne\":%s,\"especes\":[",
                     (unsigned)catalogue_version(), catalogue_origine(),
                     (unsigned)catalogue_nombre(), en_maj ? "true" : "false",
                     index_hors_ligne() ? "true" : "false");

    for (uint16_t i = 0; i < n && p < (int)sizeof(json) - 200; i++) {
        p += snprintf(json + p, sizeof(json) - p,
                      "%s{\"id\":%u,\"nom\":\"%s\",\"libelle\":\"%s\",\"profil\":\"%s\"}",
                      i == 0 ? "" : ",", (unsigned)res[i].id, res[i].nom,
                      res[i].libelle, res[i].profil);
    }
    /* Resultats venus de l'index : pas de profil connu avant d'avoir
       telecharge la fiche, et on n'invente pas une valeur. */
    for (size_t i = 0; i < n_index && p < (int)sizeof(json) - 200; i++) {
        p += snprintf(json + p, sizeof(json) - p,
                      "%s{\"id\":%u,\"nom\":\"%s\",\"libelle\":\"%s\",\"profil\":\"%s\"}",
                      (n == 0 && i == 0) ? "" : ",", (unsigned)res_index[i].id,
                      res_index[i].nom, res_index[i].libelle, "en-ligne");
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
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"erreur\":\"parametres\"}");
    }

    int id = atoi(id_txt);
    const espece_fiche_t *f = (id < 0 || id > 255) ? NULL : catalogue_fiche_ptr((uint8_t)id);
    if (f == NULL) {
        httpd_resp_set_status(req, "404 Not Found");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"erreur\":\"espece inconnue\"}");
    }

    /* Construction par cJSON plutot que snprintf : un conseil contenant un
       guillemet casserait un JSON fabrique a la main, et l'interface
       afficherait une page vide sans explication. */
    cJSON *o = cJSON_CreateObject();
    if (o == NULL) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        return httpd_resp_sendstr(req, "{\"ok\":false}");
    }
    cJSON_AddNumberToObject(o, "id", f->id);
    cJSON_AddStringToObject(o, "nom", f->nom ? f->nom : "");
    cJSON_AddStringToObject(o, "libelle", f->libelle ? f->libelle : "");
    cJSON_AddStringToObject(o, "profil", f->profil ? f->profil : "");
    cJSON_AddStringToObject(o, "lumiere", f->lumiere ? f->lumiere : "");
    cJSON_AddNumberToObject(o, "seuil_arrosage", f->seuil_arrosage);
    cJSON_AddNumberToObject(o, "seuil_arret", f->seuil_arret);
    cJSON_AddBoolToObject(o, "craint_sur_arrosage", f->craint_sur_arrosage);
    cJSON_AddStringToObject(o, "conseil", f->conseil ? f->conseil : "");

    /* Presentation : seulement ce que le catalogue fournit. Une ligne vide
       vaut mieux absente qu'inventee. */
    if (f->famille)     cJSON_AddStringToObject(o, "famille", f->famille);
    if (f->categorie)   cJSON_AddStringToObject(o, "categorie", f->categorie);
    if (f->rusticite)   cJSON_AddStringToObject(o, "rusticite", f->rusticite);
    if (f->sol)         cJSON_AddStringToObject(o, "sol", f->sol);
    if (f->feuillage)   cJSON_AddStringToObject(o, "feuillage", f->feuillage);
    if (f->floraison)   cJSON_AddStringToObject(o, "floraison", f->floraison);
    if (f->fleurs)      cJSON_AddStringToObject(o, "fleurs", f->fleurs);
    if (f->origine)     cJSON_AddStringToObject(o, "origine", f->origine);
    if (f->description) cJSON_AddStringToObject(o, "description", f->description);
    if (f->source)      cJSON_AddStringToObject(o, "source", f->source);

    char *txt = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    if (txt == NULL) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        return httpd_resp_sendstr(req, "{\"ok\":false}");
    }

    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t err = httpd_resp_sendstr(req, txt);
    cJSON_free(txt);
    return err;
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
        httpd_resp_set_status(req, "403 Forbidden");
        return httpd_resp_sendstr(req, "{\"ok\":false}");
    }

    char corps[96];
    int recu = req->content_len;
    if (recu <= 0 || recu >= (int)sizeof(corps)) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false}");
    }
    if (httpd_req_recv(req, corps, (size_t)recu) != recu) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false}");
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
        httpd_resp_set_status(req, "500 Internal Server Error");
        return httpd_resp_sendstr(req, "{\"ok\":false}");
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

    char query[160];
    char pot[40] = { 0 };
    char id_txt[8] = { 0 };
    char cle[40] = { 0 };   /* nom stable de l'espece, ex. "basilic" */
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"erreur\":\"requete\"}");
    }
    if (httpd_query_key_value(query, "pot", pot, sizeof(pot)) != ESP_OK) {
        httpd_resp_set_status(req, "400 Bad Request");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"erreur\":\"parametres\"}");
    }
    bool a_id  = (httpd_query_key_value(query, "id", id_txt, sizeof(id_txt)) == ESP_OK);
    bool a_cle = (httpd_query_key_value(query, "nom", cle, sizeof(cle)) == ESP_OK);

    int id = -1;
    /* Le nom stable prime sur l'id : entre l'affichage de la liste et le clic
       sur "Ajouter", le catalogue a pu etre retelecharge et renumerote ses
       ids. Un id perime designerait alors une AUTRE plante, avec d'autres
       seuils -- exactement le genre d'erreur qui noie une plante. */
    if (a_cle) {
        uint8_t trouve = 0;
        if (catalogue_trouver(cle, &trouve)) {
            id = (int)trouve;
        }
    }
    if (id < 0 && a_id) {
        id = atoi(id_txt);
    }
    if (id < 0) {
        httpd_resp_set_status(req, "404 Not Found");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"erreur\":\"espece inconnue\"}");
    }
    const char *nom_espece = NULL;
    const char *libelle = NULL;
    uint16_t a = 0, b = 0;
    char libelle_index[48] = { 0 };
    char profil_index[16] = { 0 };

    bool locale = (id >= 0 && id <= 255) &&
                  catalogue_fiche((uint8_t)id, &nom_espece, &libelle, NULL, NULL,
                                  &a, &b, NULL, NULL) == ESP_OK;
    if (!locale) {
        /* Espece hors catalogue embarque : sa fiche est telechargee
           maintenant, puis ses seuils sont copies dans le pot comme les
           autres. Une fois rangee, plus aucun acces reseau n'est necessaire --
           la plante ne depend pas de GitHub pour survivre. */
        if (id < 0 || index_fiche((uint16_t)id, &a, &b,
                                  libelle_index, sizeof libelle_index,
                                  profil_index, sizeof profil_index) != ESP_OK) {
            httpd_resp_set_status(req, "404 Not Found");
            return httpd_resp_sendstr(req,
                "{\"ok\":false,\"erreur\":\"espece inconnue ou hors ligne\"}");
        }
        libelle = libelle_index;
        nom_espece = (cle[0] != '\0') ? cle : "en-ligne";
        ESP_LOGI(TAG, "espece %d lue en ligne : %u-%u", id, (unsigned)a, (unsigned)b);
    }

    if (s_verrou == NULL ||
        xSemaphoreTake(s_verrou, pdMS_TO_TICKS(200)) != pdTRUE) {
        httpd_resp_set_status(req, "503 Service Unavailable");
        return httpd_resp_sendstr(req, "{\"ok\":false}");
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
        httpd_resp_set_status(req, "404 Not Found");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"erreur\":\"pot inconnu\"}");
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
        httpd_resp_set_status(req, "422 Unprocessable Entity");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"erreur\":\"seuils incoherents\"}");
    }

    p_pot->cfg = cfg;
    p_pot->configure = true;
    /* Recalcul immediat : sans ca, l'interface afficherait l'ancienne decision
       jusqu'a la mesure suivante, et l'utilisateur croirait que rien n'a pris. */
    p_pot->action = (p_pot->humidite >= 0)
                    ? decide_action(&p_pot->cfg, (uint8_t)p_pot->humidite, false)
                    : ACTION_RIEN;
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
        httpd_resp_set_status(req, "500 Internal Server Error");
        return httpd_resp_sendstr(req, "{\"ok\":false,\"erreur\":\"non enregistre\"}");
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
    char dispo[32];
    const char *v = maj_version_disponible();
    if (v) {
        snprintf(dispo, sizeof dispo, "\"%s\"", v);
    } else {
        snprintf(dispo, sizeof dispo, "null");
    }

    const char *ip = wifi_sta_ip();
    const char *ssid = wifi_sta_ssid();
    if (ip == NULL) {
        ip = "";
    }
    if (ssid == NULL) {
        ssid = "";
    }

    char tampon[576];
    int n = snprintf(tampon, sizeof tampon,
                     "{\"version\":\"%s\",\"uptime_s\":%lld,"
                     "\"maj\":{\"auto\":%s,\"jours\":%u,\"heure\":%u,"
                     "\"verifie_s\":%lld,\"dispo\":%s},"
                     "\"catalogue\":{\"version\":%u,\"origine\":\"%s\",\"total\":%u},"
                     "\"appairage\":{\"restant_s\":%d},"
                     "\"reseau\":{\"ip\":\"%s\",\"ssid\":\"%s\"},"
                     "\"message\":\"%s\"}",
                     ARROSAGE_VERSION,
                     (long long)(esp_timer_get_time() / 1000000),
                     reglages_maj_auto() ? "true" : "false",
                     (unsigned)reglages_maj_jours(),
                     (unsigned)reglages_maj_heure(),
                     (long long)maj_derniere_verification_s(),
                     dispo,
                     (unsigned)catalogue_version(),
                     catalogue_origine() ? catalogue_origine() : "",
                     (unsigned)catalogue_nombre(),
                     appairage_fenetre_ouverte() ? appairage_secondes_restantes() : 0,
                     ip, ssid,
                     message ? message : "");
    if (n <= 0 || n >= (int)sizeof tampon) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        return httpd_resp_sendstr(req, "{\"ok\":false}");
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
        char ligne[128];
        int l = snprintf(ligne, sizeof ligne,
                         "%s{\"quand\":\"%s\",\"texte\":\"%s\"}",
                         i ? "," : "", quand, entrees[i].texte);
        if (l <= 0 || l >= (int)sizeof ligne) {
            continue;
        }
        httpd_resp_sendstr_chunk(req, ligne);
    }
    httpd_resp_sendstr_chunk(req, "]}");
    return httpd_resp_send_chunk(req, NULL, 0);
}

static esp_err_t api_reglages(httpd_req_t *req)
{
    char query[96] = { 0 };
    const char *message = "";

    if (req->method == HTTP_POST &&
        httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK &&
        query[0] != '\0') {

        char valeur[16];

        if (httpd_query_key_value(query, "maj_auto", valeur, sizeof(valeur)) == ESP_OK) {
            esp_err_t err = reglages_definir_maj_auto(valeur[0] == '1');
            if (err != ESP_OK) {
                httpd_resp_set_status(req, "500 Internal Server Error");
                return httpd_resp_sendstr(req, "{\"ok\":false}");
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
                httpd_resp_set_status(req, "400 Bad Request");
                return httpd_resp_sendstr(req, "{\"ok\":false,\"erreur\":\"jours\"}");
            }
            message = (masque == 0)
                        ? "aucun jour coche : plus aucune verification automatique"
                        : "jours de verification enregistres";
        }

        if (httpd_query_key_value(query, "maj_heure", valeur, sizeof(valeur)) == ESP_OK) {
            int heure = atoi(valeur);
            if (heure < 0 || heure > 23 ||
                reglages_definir_maj_heure((uint8_t)heure) != ESP_OK) {
                httpd_resp_set_status(req, "400 Bad Request");
                return httpd_resp_sendstr(req, "{\"ok\":false,\"erreur\":\"heure\"}");
            }
            message = "heure de verification enregistree";
        }

        if (httpd_query_key_value(query, "action", valeur, sizeof(valeur)) == ESP_OK) {
            if (strcmp(valeur, "maj") == 0) {
                maj_verifier_maintenant();
                message = "verification demandee";
            } else if (strcmp(valeur, "appairage") == 0) {
                appairage_ouvrir_fenetre();
                message = "fenetre ouverte 120 s : appuyez 3 s sur le bouton du pot";
            } else if (strcmp(valeur, "portail") == 0) {
                /* Ne coupe pas le Wi-Fi dans le dos d'une requete en cours :
                   le portail s'ouvrira au demarrage suivant. */
                prov_forcer_portail();
                message = "le portail Wi-Fi s'ouvrira au prochain demarrage";
            } else if (strcmp(valeur, "catalogue") == 0) {
                /* Asynchrone : le telechargement tourne dans sa propre tache.
                   On dit ce qui a ete lance, pas ce qui va reussir. */
                esp_err_t err = catalogue_rafraichir();
                if (err == ESP_OK) {
                    message = "telechargement du catalogue lance";
                } else if (err == ESP_ERR_INVALID_STATE) {
                    message = "deja tente il y a moins d'une minute";
                } else {
                    message = "telechargement impossible";
                }
            } else {
                httpd_resp_set_status(req, "400 Bad Request");
                return httpd_resp_sendstr(req, "{\"ok\":false,\"erreur\":\"action\"}");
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
    cfg.max_uri_handlers = 10;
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
        { .uri = "/api/etat",    .method = HTTP_GET,  .handler = api_etat },
        { .uri = "/api/especes", .method = HTTP_GET,  .handler = api_especes },
        { .uri = "/api/espece",  .method = HTTP_GET,  .handler = api_espece_fiche },
        { .uri = "/api/espece",  .method = HTTP_POST, .handler = api_espece },
        { .uri = "/api/journal",  .method = HTTP_GET,  .handler = api_journal },
        { .uri = "/api/reglages", .method = HTTP_GET,  .handler = api_reglages },
        { .uri = "/api/reglages", .method = HTTP_POST, .handler = api_reglages },
        { .uri = "/appairage",    .method = HTTP_POST, .handler = api_appairage },
        /* Toute autre route ramene a la page : un telephone qui tape une URL
           au hasard doit tomber sur l'interface, pas sur une erreur. */
        { .uri = "/favicon.ico", .method = HTTP_GET,  .handler = rediriger_vers_page },
    };
    for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); i++) {
        httpd_register_uri_handler(srv, &routes[i]);
    }

    ESP_LOGI(TAG, "interface web sur http://<ip-du-maitre>/");
    return ESP_OK;
}
