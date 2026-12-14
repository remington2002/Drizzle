#include "catalogue.h"

#include "journal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_spiffs.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "especes.h"
#include "horloge.h"

static const char *TAG = "catalogue";

/* L'URL du catalogue. Prive : le fichier est dans le depot, mais un depot
   prive exige un jeton pour le raw. On utilise donc une URL publique de
   contenu... a definir par Remy. En attendant, le catalogue compile sert de
   source et le telechargement echoue proprement. */
#ifndef CATALOGUE_URL
#define CATALOGUE_URL "https://raw.githubusercontent.com/remington2002/Drizzle/main/catalogue/especes.json"
#endif

#define CHEMIN_FLASH "/spiffs/especes.json"
/* Date du dernier telechargement reussi, en secondes epoch. Fichier a part
   plutot qu'une entree NVS : il doit disparaitre avec le catalogue, sinon une
   purge laisserait une date orpheline qui ferait croire a une copie valide. */
#define CHEMIN_TEMPS "/spiffs/especes.temps"
/* Duree de validite du catalogue telecharge. Au-dela, il est purge et devra
   etre retelecharge si l'utilisateur veut ajouter une plante. */
#define VALIDITE_S (24 * 3600)
#define TAILLE_MAX   262144   /* 256 Ko : le fichier fait 11 Ko aujourd'hui,
                                 de la marge pour plusieurs centaines d'especes. */
#define MAX_ESPECES  512

/* Une fiche decodee. Les chaines pointent dans le buffer JSON garde en
   memoire : on ne duplique rien, on decode une fois. */
/* Le catalogue travaille sur le type public : une seule definition, donc
   aucun risque de desynchronisation entre ce qui est stocke et ce qui est lu
   par le serveur HTTP. */
typedef espece_fiche_t fiche_t;

static fiche_t  *s_fiches        = NULL;
static uint16_t  s_nb            = 0;
static char     *s_buffer        = NULL;  /* texte JSON brut, possede */
/* L'arbre cJSON est garde EN VIE : les fiches pointent dans ses chaines
   (jnom->valuestring). Le liberer juste apres le decodage laissait toutes les
   fiches pointer sur de la memoire rendue au tas -- que lwIP recyclait
   aussitot en paquets reseau. Le catalogue affichait alors des noms
   d'especes pris dans du trafic UPnP. */
static cJSON    *s_arbre         = NULL;
static uint32_t  s_version       = 0;
static const char *s_origine     = "compile";
static SemaphoreHandle_t s_lock  = NULL;
static bool      s_rafraichit    = false;
static bool      s_spiffs_monte  = false;

/* ---------------------------------------------------------------- */
/* Secours compile : les 18 especes de especes.c                     */
/* ---------------------------------------------------------------- */

static void charger_compile(void)
{
    if (s_arbre != NULL) {
        /* On repasse sur les chaines en flash : garder l'arbre ne servirait a
           rien et sa duree de vie deviendrait ambigue. */
        cJSON_Delete(s_arbre);
        s_arbre = NULL;
        s_buffer = NULL;
    }
    uint8_t n = especes_nombre();
    if (n > MAX_ESPECES) {
        n = MAX_ESPECES;
    }
    for (uint8_t i = 0; i < n; i++) {
        const espece_t *e = NULL;
        if (especes_fiche(i, &e) != ESP_OK) {
            continue;
        }
        /* Le catalogue compile est en const : on pointe dessus, on ne le
           libere pas. s_origine == "compile" l'indique. */
        s_fiches[s_nb].id = e->id;
        s_fiches[s_nb].nom = (char *)e->nom;
        s_fiches[s_nb].libelle = (char *)e->libelle;
        s_fiches[s_nb].profil = (char *)especes_profil_nom(e->profil);
        s_fiches[s_nb].lumiere = (char *)especes_lumiere_nom(e->lumiere);
        s_fiches[s_nb].conseil = (char *)e->conseil;
        s_fiches[s_nb].seuil_arrosage = e->seuil_arrosage;
        s_fiches[s_nb].seuil_arret = e->seuil_arret;
        s_fiches[s_nb].craint_sur_arrosage = e->craint_sur_arrosage;
        s_nb++;
    }
    s_origine = "compile";
    ESP_LOGW(TAG, "repli sur le catalogue compile (%u especes)", s_nb);
}

/* ---------------------------------------------------------------- */
/* Validation : un catalogue malforme ne doit JAMAIS pouvoir          */
/* configurer un pot. Une erreur ici noie une plante pour de bon.     */
/* ---------------------------------------------------------------- */

static bool valider(fiche_t *f)
{
    if (f->seuil_arrosage >= f->seuil_arret) {
        ESP_LOGE(TAG, "id %u : seuil_arrosage (%u) >= seuil_arret (%u)",
                 f->id, f->seuil_arrosage, f->seuil_arret);
        return false;
    }
    if (f->seuil_arret > 100) {
        ESP_LOGE(TAG, "id %u : seuil_arret > 100", f->id);
        return false;
    }
    if (f->nom == NULL || f->nom[0] == '\0') {
        ESP_LOGE(TAG, "id %u : nom vide", f->id);
        return false;
    }
    return true;
}

/* ---------------------------------------------------------------- */
/* Decodage du JSON                                                  */
/* ---------------------------------------------------------------- */

/* Retourne true si le catalogue a ete charge. En cas d'echec, l'ancien
   catalogue reste en place : on ne casse pas un systeme qui marche avec un
   fichier douteux. */
/* Lit un champ texte facultatif. Retourne NULL si absent, vide ou d'un autre
   type : l'appelant n'a donc rien a verifier. */
static char *chaine_ou_null(const cJSON *item, const char *cle)
{
    cJSON *j = cJSON_GetObjectItem((cJSON *)item, cle);
    if (j == NULL || !cJSON_IsString(j) || j->valuestring == NULL) {
        return NULL;
    }
    return (j->valuestring[0] == '\0') ? NULL : (char *)j->valuestring;
}

static bool decoder(const char *texte, size_t longueur)
{
    /* Fenetre de quelques millisecondes : rien d'autre ne s'alloue pendant
       l'analyse, donc l'ecart mesure vraiment le cout du catalogue en RAM. */
    size_t ram_avant = esp_get_free_heap_size();
    cJSON *racine = cJSON_ParseWithLength(texte, longueur);
    if (racine == NULL) {
        ESP_LOGE(TAG, "JSON invalide");
        return false;
    }

    bool ok = false;
    cJSON *liste = cJSON_GetObjectItem(racine, "especes");
    cJSON *ver = cJSON_GetObjectItem(racine, "version");

    if (!cJSON_IsArray(liste)) {
        ESP_LOGE(TAG, "champ 'especes' absent ou invalide");
        goto fin;
    }

    int n = cJSON_GetArraySize(liste);
    if (n <= 0 || n > MAX_ESPECES) {
        ESP_LOGE(TAG, "nombre d'especes invalide : %d", n);
        goto fin;
    }

    /* On decode dans un tableau temporaire : si une seule fiche est
       invalide, on jette tout le fichier plutot que de servir un catalogue
       a moitie correct. Un client qui choisit une plante et decouvre que le
       pot ne s'arme pas est pire que pas de mise a jour. */
    /* Allocation PROPORTIONNELLE au fichier, pas un tableau fixe.
     *
     * MAX_ESPECES fiches fixes coutaient 512 x sizeof(fiche_t) : 20 Ko avant,
     * 57 Ko depuis l'ajout des champs de presentation. Sur un C6 ou il reste
     * 80 Ko de tas avec le Wi-Fi, le broker et la pile TLS, l'allocation
     * echouait et le catalogue distant ne s'installait JAMAIS -- sans autre
     * message que "memoire insuffisante" dans le journal serie. */
    int nb_items = cJSON_GetArraySize(liste);
    if (nb_items <= 0) {
        ESP_LOGE(TAG, "catalogue vide");
        goto fin;
    }
    if (nb_items > MAX_ESPECES) {
        ESP_LOGW(TAG, "%d especes : on en garde %d", nb_items, MAX_ESPECES);
        nb_items = MAX_ESPECES;
    }
    fiche_t *tmp = calloc((size_t)nb_items, sizeof(fiche_t));
    if (tmp == NULL) {
        ESP_LOGE(TAG, "memoire insuffisante (%d fiches, tas libre %u)",
                 nb_items, (unsigned)esp_get_free_heap_size());
        goto fin;
    }

    uint16_t k = 0;
    cJSON *item = NULL;
    cJSON_ArrayForEach(item, liste) {
        cJSON *jid = cJSON_GetObjectItem(item, "id");
        cJSON *jnom = cJSON_GetObjectItem(item, "nom");
        cJSON *jlib = cJSON_GetObjectItem(item, "libelle");
        cJSON *ja = cJSON_GetObjectItem(item, "seuil_arrosage");
        cJSON *jb = cJSON_GetObjectItem(item, "seuil_arret");

        if (!cJSON_IsNumber(jid) || !cJSON_IsString(jnom) ||
            !cJSON_IsNumber(ja) || !cJSON_IsNumber(jb)) {
            ESP_LOGE(TAG, "fiche %u : champs obligatoires manquants", k);
            free(tmp);
            goto fin;
        }

        int id = jid->valueint;
        if (id < 0 || id > 255) {
            ESP_LOGE(TAG, "fiche %u : id hors 0-255", k);
            free(tmp);
            goto fin;
        }

        tmp[k].id = (uint8_t)id;
        tmp[k].nom = (char *)jnom->valuestring;
        /* Champs de presentation, tous facultatifs : absents = NULL, et
           l'interface n'affiche simplement pas la ligne. On ne remplit jamais
           une case vide par une valeur inventee. */
        tmp[k].famille     = chaine_ou_null(item, "famille");
        tmp[k].categorie   = chaine_ou_null(item, "categorie");
        tmp[k].rusticite   = chaine_ou_null(item, "rusticite");
        tmp[k].sol         = chaine_ou_null(item, "sol");
        tmp[k].feuillage   = chaine_ou_null(item, "feuillage");
        tmp[k].floraison   = chaine_ou_null(item, "floraison");
        tmp[k].fleurs      = chaine_ou_null(item, "fleurs");
        tmp[k].origine     = chaine_ou_null(item, "origine");
        tmp[k].description = chaine_ou_null(item, "description");
        tmp[k].source      = chaine_ou_null(item, "source");
        tmp[k].libelle = cJSON_IsString(jlib) ? (char *)jlib->valuestring
                                              : (char *)jnom->valuestring;
        cJSON *jp = cJSON_GetObjectItem(item, "profil");
        tmp[k].profil = cJSON_IsString(jp) ? (char *)jp->valuestring
                                           : (char *)"modere";
        cJSON *jl = cJSON_GetObjectItem(item, "lumiere");
        tmp[k].lumiere = cJSON_IsString(jl) ? (char *)jl->valuestring
                                            : (char *)"inconnue";
        cJSON *jc = cJSON_GetObjectItem(item, "conseil");
        tmp[k].conseil = cJSON_IsString(jc) ? (char *)jc->valuestring : (char *)"";
        cJSON *jcrain = cJSON_GetObjectItem(item, "craint_sur_arrosage");
        tmp[k].craint_sur_arrosage = cJSON_IsTrue(jcrain);

        int a = ja->valueint, b = jb->valueint;
        if (a < 0 || b < 0 || a > 100 || b > 100) {
            ESP_LOGE(TAG, "fiche %u : seuils hors 0-100", k);
            free(tmp);
            goto fin;
        }
        tmp[k].seuil_arrosage = (uint16_t)a;
        tmp[k].seuil_arret = (uint16_t)b;

        if (!valider(&tmp[k])) {
            free(tmp);
            goto fin;
        }
        k++;
    }

    /* Ids uniques : un doublon ferait afficher deux fois la meme plante et
       enverrait l'un des deux pots sur la mauvaise fiche. */
    for (uint16_t i = 0; i < k; i++) {
        for (uint16_t j = i + 1; j < k; j++) {
            if (tmp[i].id == tmp[j].id) {
                ESP_LOGE(TAG, "id %u en double", tmp[i].id);
                free(tmp);
                goto fin;
            }
        }
    }

    /* Validation passee : on remplace l'ancien catalogue d'un seul coup.
       Les chaines pointent dans `texte`, qui devient s_buffer : l'ancien
       buffer n'est libere qu'APRES la bascule, sinon les fiches en cours
       d'utilisation pointeraient dans le vide.
       ATTENTION : ne jamais free() le catalogue compile, ses chaines sont en
       flash const -- d'ou le test sur s_origine. */
    char *ancien = s_buffer;
    cJSON *ancien_arbre = s_arbre;
    bool ancien_possede = (s_origine != NULL && strcmp(s_origine, "compile") != 0);
    s_buffer = (char *)texte;
    s_arbre = racine;
    uint32_t version_precedente = s_version;
    free(s_fiches);
    s_fiches = tmp;
    s_nb = k;
    s_version = cJSON_IsNumber(ver) ? (uint32_t)ver->valueint : 0;
    /* Les fiches viennent de basculer sur le nouvel arbre : l'ancien peut
       alors etre libere sans laisser de pointeur dans le vide. */
    if (ancien_possede) {
        free(ancien);
    }
    if (ancien_arbre != NULL) {
        cJSON_Delete(ancien_arbre);
    }

    ESP_LOGI(TAG, "catalogue charge : %u especes, version %u, %d o de RAM",
             s_nb, (unsigned)s_version,
             (int)(ram_avant - esp_get_free_heap_size()));
    /* Rien ici : au demarrage le maitre relit la liste embarquee, ce n'est pas
       un evenement. Le journal ne parle que d'un catalogue telecharge, dans
       tache_rafraichir(). */
    (void)version_precedente;
    ok = true;

fin:
    if (!ok) {
        /* Echec : rien n'a bascule, l'arbre ne sert a personne. */
        cJSON_Delete(racine);
    }
    return ok;
}

/* ---------------------------------------------------------------- */
/* Flash                                                             */
/* ---------------------------------------------------------------- */

static bool monter_spiffs(void)
{
    if (s_spiffs_monte) {
        return true;
    }
    esp_vfs_spiffs_conf_t conf = {
        .base_path = "/spiffs",
        .partition_label = "www",
        .max_files = 4,
        .format_if_mount_failed = true,
    };
    esp_err_t err = esp_vfs_spiffs_register(&conf);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "montage SPIFFS : %s", esp_err_to_name(err));
        return false;
    }
    s_spiffs_monte = true;
    return true;
}

static bool charger_flash(void)
{
    if (!monter_spiffs()) {
        return false;
    }
    FILE *f = fopen(CHEMIN_FLASH, "rb");
    if (f == NULL) {
        return false;
    }
    fseek(f, 0, SEEK_END);
    long taille = ftell(f);
    fseek(f, 0, SEEK_SET);

    if (taille <= 0 || taille > TAILLE_MAX) {
        ESP_LOGW(TAG, "catalogue en flash de taille invalide (%ld)", taille);
        fclose(f);
        return false;
    }

    char *texte = malloc((size_t)taille + 1);
    if (texte == NULL) {
        fclose(f);
        return false;
    }
    size_t lu = fread(texte, 1, (size_t)taille, f);
    fclose(f);
    texte[lu] = '\0';

    if (!decoder(texte, lu)) {
        free(texte);
        return false;
    }
    s_origine = "flash";
    return true;
}

static bool sauver_flash(const char *texte, size_t longueur)
{
    if (!monter_spiffs()) {
        return false;
    }
    FILE *f = fopen(CHEMIN_FLASH, "wb");
    if (f == NULL) {
        ESP_LOGE(TAG, "ecriture flash impossible");
        return false;
    }
    size_t ecrit = fwrite(texte, 1, longueur, f);
    fclose(f);
    if (ecrit != longueur) {
        ESP_LOGE(TAG, "ecriture partielle : %u/%u", (unsigned)ecrit, (unsigned)longueur);
        return false;
    }
    return true;
}

/* Date du dernier telechargement. 0 = jamais telecharge, ou horloge absente :
   dans les deux cas la copie est traitee comme perimee. */
static uint32_t lire_temps(void)
{
    if (!monter_spiffs()) {
        return 0;
    }
    FILE *f = fopen(CHEMIN_TEMPS, "rb");
    if (f == NULL) {
        return 0;
    }
    uint32_t t = 0;
    size_t lu = fread(&t, 1, sizeof(t), f);
    fclose(f);
    return (lu == sizeof(t)) ? t : 0;
}

static void ecrire_temps(void)
{
    if (!monter_spiffs()) {
        return;
    }
    uint32_t t = (uint32_t)(horloge_epoch_ms() / 1000);
    FILE *f = fopen(CHEMIN_TEMPS, "wb");
    if (f == NULL) {
        return;
    }
    fwrite(&t, 1, sizeof(t), f);
    fclose(f);
}

bool catalogue_perime(void)
{
    uint32_t t = lire_temps();
    if (t == 0) {
        return true;
    }
    uint32_t maintenant = (uint32_t)(horloge_epoch_ms() / 1000);
    /* Horloge non synchronisee : impossible de dater la copie, on la refait
       plutot que de garder un fichier dont on ne connait pas l'age. */
    if (maintenant == 0 || maintenant < t) {
        return true;
    }
    return (maintenant - t) > VALIDITE_S;
}

/* ---------------------------------------------------------------- */
/* Telechargement                                                    */
/* ---------------------------------------------------------------- */

/* Le buffer est alloue une fois a la taille max : une realloc au fil de
   l'eau fragmenterait le tas pour un fichier qui change rarement. */
static char *s_tmp = NULL;
/* Capacite reelle du tampon ci-dessus. Le handler d'evenement doit s'y borner :
   borner a TAILLE_MAX alors que le tampon a ete reduit a 98 Ko ecrivait
   au-dela de l'allocation des que le fichier depassait la capacite. */
static size_t s_capacite = 0;

static esp_err_t evenement(esp_http_client_event_t *ev)
{
    /* Statique : le handler de l'evenement HTTP vit sur la pile de la tache
       HTTP cliente, deja utilisee par mbedTLS. Un compteur local y serait
       ecrase entre deux evenements. */
    static size_t total = 0;

    switch (ev->event_id) {
    case HTTP_EVENT_ON_CONNECTED:
        /* Remise a zero a chaque nouvelle connexion : sans ca, un second appel
           concatenerait au premier et le JSON deviendrait invalide. */
        total = 0;
        if (s_tmp != NULL) {
            s_tmp[0] = '\0';
        }
        break;
    case HTTP_EVENT_ON_DATA:
        if (s_tmp != NULL && ev->data_len > 0 && s_capacite > 1 &&
            total + (size_t)ev->data_len < s_capacite) {
            memcpy(s_tmp + total, ev->data, (size_t)ev->data_len);
            total += (size_t)ev->data_len;
            s_tmp[total] = '\0';
        }
        break;
    default:
        break;
    }
    return ESP_OK;
}

/* Alloue le tampon de reception, en descendant les tailles.
 *
 * 256 Ko d'un seul coup ne passe pas sur un C6 : le Wi-Fi, le broker et la
 * pile TLS occupent deja le tas. Un malloc de 256 Ko echouait donc
 * silencieusement et le catalogue restait sur la version compilee -- sans
 * message, puisqu'on ne journalisait que les echecs de telechargement.
 * On essaie donc 256, puis 96, puis 32 Ko, et on dit lequel a ete retenu. */
static bool allouer_tampon(void)
{
    if (s_tmp != NULL) {
        return true;
    }
    static const size_t paliers[] = { TAILLE_MAX, 98304, 32768 };
    for (size_t i = 0; i < sizeof(paliers) / sizeof(paliers[0]); i++) {
        s_tmp = malloc(paliers[i]);
        if (s_tmp != NULL) {
            s_capacite = paliers[i];
            if (i > 0) {
                ESP_LOGW(TAG, "tampon reduit a %u octets (tas libre %u)",
                         (unsigned)paliers[i],
                         (unsigned)esp_get_free_heap_size());
            }
            s_tmp[0] = '\0';
            return true;
        }
    }
    ESP_LOGE(TAG, "aucun tampon disponible (tas libre %u)",
             (unsigned)esp_get_free_heap_size());
    return false;
}

static esp_err_t telecharger(void)
{
    if (!allouer_tampon()) {
        return ESP_ERR_NO_MEM;
    }
    s_tmp[0] = '\0';

    esp_http_client_config_t cfg = {
        .url = CATALOGUE_URL,
        .event_handler = evenement,
        .timeout_ms = 12000,
        .buffer_size = 2048,
        /* Sans bundle, esp-tls refuse la poignee de main (CONFIG_ESP_TLS_INSECURE
           est desactive) : le catalogue ne se telechargeait jamais. Le contenu
           defini les seuils d'arrosage, donc le verifier n'est pas optionnel --
           un fichier injecte noierait les plantes. */
        .crt_bundle_attach = esp_crt_bundle_attach,
    };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (c == NULL) {
        ESP_LOGE(TAG, "client HTTP non cree (tas libre %u)",
                 (unsigned)esp_get_free_heap_size());
        return ESP_FAIL;
    }
    esp_err_t err = esp_http_client_perform(c);
    int code = esp_http_client_get_status_code(c);
    esp_http_client_cleanup(c);

    if (err != ESP_OK || code != 200) {
        ESP_LOGW(TAG, "telechargement : %s, HTTP %d",
                 esp_err_to_name(err), code);
        return ESP_FAIL;
    }

    size_t n = strlen(s_tmp);
    if (n == 0) {
        ESP_LOGW(TAG, "reponse vide");
        return ESP_FAIL;
    }
    /* Une reponse plus grosse que le tampon a ete tronquee par le handler :
       le JSON serait invalide pour une raison trompeuse. */
    if (s_capacite > 1 && n + 1 >= s_capacite) {
        ESP_LOGW(TAG, "catalogue tronque (%u octets lus, capacite %u)",
                 (unsigned)n, (unsigned)s_capacite);
        return ESP_FAIL;
    }

    /* Pas de copie : le tampon est donne au catalogue, sinon le pic memoire
       double (deux buffers pour un fichier de 11 Ko). Decoder prend la
       propriete de `texte` en cas de succes. */
    if (decoder(s_tmp, n)) {
        s_tmp = NULL;     /* appartient maintenant au catalogue */
        s_origine = "github";
        if (sauver_flash(s_buffer, n)) {
            ecrire_temps();
        }
        return ESP_OK;
    }
    /* Decodage refuse : on n'a rien remplace, l'ancien catalogue tient. */
    return ESP_FAIL;
}

static void tache_rafraichir(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG, "rafraichissement depuis GitHub...");
    esp_err_t err = telecharger();
    if (err == ESP_OK) {
        journal_noter("catalogue telecharge : v%u, %u especes",
                      (unsigned)catalogue_version(), (unsigned)catalogue_nombre());
        ESP_LOGI(TAG, "catalogue a jour");
    } else {
        ESP_LOGW(TAG, "catalogue inchange (GitHub injoignable ou fichier invalide)");
    }
    if (s_lock != NULL) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_rafraichit = false;
        xSemaphoreGive(s_lock);
    }
    vTaskDelete(NULL);
}

/* ---------------------------------------------------------------- */
/* API publique                                                      */
/* ---------------------------------------------------------------- */

/* Efface une copie perimee. Role de maintenance : sans ca, un boitier
   garderait indefiniment un catalogue de l'an dernier, avec des seuils qu'on
   a peut-etre corriges depuis. */
static void catalogue_purger(void)
{
    if (!catalogue_perime()) {
        return;
    }
    if (!monter_spiffs()) {
        return;
    }
    remove(CHEMIN_FLASH);
    remove(CHEMIN_TEMPS);
    ESP_LOGI(TAG, "catalogue telecharge perime : purge");
}

esp_err_t catalogue_demarrer(void)
{
    if (s_lock == NULL) {
        s_lock = xSemaphoreCreateMutex();
    }
    if (s_fiches == NULL) {
        s_fiches = calloc(MAX_ESPECES, sizeof(fiche_t));
        if (s_fiches == NULL) {
            return ESP_ERR_NO_MEM;
        }
    }

    /* Aucun acces reseau ici : le catalogue n'est telecharge que si
       l'utilisateur ouvre la liste des especes (cf. api_especes). Un boitier
       qui redemarre dix fois par jour ne doit pas produire dix connexions. */
    catalogue_purger();
    if (!charger_flash()) {
        /* charger_flash a pu laisser s_nb a 0 sans rien charger : on repart
           d'un tableau vide avant le repli, sinon les fiches compilees
           s'ajouteraient a un contenu partiel. */
        s_nb = 0;
        s_buffer = NULL;
        charger_compile();
    }

    return ESP_OK;
}

esp_err_t catalogue_rafraichir(void)
{
    if (s_lock == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    /* Un essai par minute au plus : sans cette garde, une recherche sans
       Internet relancerait un telechargement (et son attente TLS) a chaque
       frappe dans le champ de recherche.
       Le drapeau separe le "premier essai" du delai : une date initialisee a
       zero bloquait le tout premier telechargement quand le boitier venait de
       demarrer, puisque l'horloge monotone repart de zero. */
    static bool deja_tente = false;
    static int64_t dernier_essai_ms = 0;
    int64_t maintenant = esp_timer_get_time() / 1000;
    if (deja_tente && (maintenant - dernier_essai_ms) < 60 * 1000) {
        return ESP_ERR_INVALID_STATE;
    }
    deja_tente = true;
    dernier_essai_ms = maintenant;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    bool deja = s_rafraichit;
    s_rafraichit = true;
    xSemaphoreGive(s_lock);

    if (deja) {
        return ESP_ERR_INVALID_STATE;
    }
    /* 8 Ko de pile : cJSON en consomme, et un debordement ici tuerait la
       carte silencieusement au premier rafraichissement. */
    if (xTaskCreate(tache_rafraichir, "catalogue", 8192, NULL, 3, NULL) != pdPASS) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_rafraichit = false;
        xSemaphoreGive(s_lock);
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

uint16_t catalogue_nombre(void)
{
    return s_nb;
}

uint32_t catalogue_version(void)
{
    return s_version;
}

const char *catalogue_origine(void)
{
    return s_origine;
}

/* Recherche insensible a la casse, sur nom + libelle. Pas de recherche
   floue : l'utilisateur tape "cact" et doit voir "Cactus". */
static bool correspond(const fiche_t *f, const char *texte)
{
    if (texte == NULL || texte[0] == '\0') {
        return true;
    }
    /* Normalisation du texte cherche : minuscules, sans accents saisis.
       On ne touche pas au catalogue, seulement au texte tape. */
    char norm[64];
    size_t n = 0;
    for (const char *p = texte; *p && n < sizeof(norm) - 1; p++, n++) {
        char c = *p;
        if (c >= 'A' && c <= 'Z') {
            c = (char)(c - 'A' + 'a');
        }
        norm[n] = c;
    }
    norm[n] = '\0';

    char bas[160];
    size_t m = 0;
    for (const char *p = f->nom; *p && m < sizeof(bas) - 1; p++, m++) {
        char c = *p;
        if (c >= 'A' && c <= 'Z') {
            c = (char)(c - 'A' + 'a');
        }
        bas[m] = c;
    }
    bas[m] = '\0';
    if (strstr(bas, norm) != NULL) {
        return true;
    }

    m = 0;
    for (const char *p = f->libelle; *p && m < sizeof(bas) - 1; p++, m++) {
        char c = *p;
        if (c >= 'A' && c <= 'Z') {
            c = (char)(c - 'A' + 'a');
        }
        bas[m] = c;
    }
    bas[m] = '\0';
    return strstr(bas, norm) != NULL;
}

uint16_t catalogue_chercher(const char *texte, espece_resultat_t *resultats,
                            uint16_t max)
{
    if (resultats == NULL || max == 0) {
        return 0;
    }
    uint16_t k = 0;
    for (uint16_t i = 0; i < s_nb && k < max; i++) {
        if (correspond(&s_fiches[i], texte)) {
            resultats[k].id = s_fiches[i].id;
            resultats[k].nom = s_fiches[i].nom;
            resultats[k].libelle = s_fiches[i].libelle;
            resultats[k].profil = s_fiches[i].profil;
            k++;
        }
    }
    return k;
}

esp_err_t catalogue_fiche(uint8_t id, const char **nom, const char **libelle,
                          const char **profil, const char **lumiere,
                          uint16_t *seuil_arrosage, uint16_t *seuil_arret,
                          bool *craint_sur_arrosage, const char **conseil)
{
    if (nom == NULL || seuil_arrosage == NULL || seuil_arret == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    for (uint16_t i = 0; i < s_nb; i++) {
        if (s_fiches[i].id == id) {
            *nom = s_fiches[i].nom;
            if (libelle) *libelle = s_fiches[i].libelle;
            if (profil) *profil = s_fiches[i].profil;
            if (lumiere) *lumiere = s_fiches[i].lumiere;
            *seuil_arrosage = s_fiches[i].seuil_arrosage;
            *seuil_arret = s_fiches[i].seuil_arret;
            if (craint_sur_arrosage) *craint_sur_arrosage = s_fiches[i].craint_sur_arrosage;
            if (conseil) *conseil = s_fiches[i].conseil;
            return ESP_OK;
        }
    }
    return ESP_ERR_NOT_FOUND;
}

const espece_fiche_t *catalogue_fiche_ptr(uint8_t id)
{
    for (uint16_t i = 0; i < s_nb; i++) {
        if (s_fiches[i].id == id) {
            return &s_fiches[i];
        }
    }
    return NULL;
}

bool catalogue_trouver(const char *nom, uint8_t *id)
{
    if (nom == NULL || id == NULL) {
        return false;
    }
    for (uint16_t i = 0; i < s_nb; i++) {
        if (strcmp(s_fiches[i].nom, nom) == 0) {
            *id = s_fiches[i].id;
            return true;
        }
    }
    return false;
}
