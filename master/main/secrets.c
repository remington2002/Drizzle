#include "secrets.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "esp_random.h"
#include "nvs.h"
#include "nvs_flash.h"

static const char *TAG = "secrets";

/* Un espace de noms a part : effacer les secrets du boitier ne doit pas
   toucher la configuration des pots, et inversement. */
#define NVS_ESPACE "drizzle_sec"
#define CLE_MQTT   "mqtt_passe"
#define CLE_ADMIN  "admin_code"

/* Alphabet sans caracteres ambigus : ni 0/O, ni 1/l/I. Il fait exactement 32
 * caracteres (23 lettres + 8 chiffres + le souligne), donc le modulo sur
 * ALPHABET_TAILLE est un masque binaire : aucune valeur n'est favorisee.
 *
 * Personne ne le recopie a la main : le mot de passe part du maitre au pot a
 * l'appairage. L'alphabet sans ambiguite sert au diagnostic quand on lit un
 * journal, pas a la saisie. */
static const char ALPHABET[] = "abcdefghjkmnpqrstuvwxyz23456789_";
#define ALPHABET_TAILLE 32

static char s_mqtt[SECRETS_LONGUEUR + 1];
static char s_admin[SECRETS_LONGUEUR + 1];
static bool s_premier = false;
static bool s_charge = false;

/* Genere SECRETS_LONGUEUR caracteres depuis esp_random().
 * esp_random() est le generateur materiel du C6 : il est seme par le bruit
 * radio, pas par l'horloge. rand() serait reproductible entre deux boitiers
 * demarres a la meme seconde -- tous les kits auraient le meme mot de passe,
 * donc n'importe quel pot pourrait se faire passer pour le maitre d'un autre. */
static void generer(char *sortie) {
    for (int i = 0; i < SECRETS_LONGUEUR; i++) {
        /* Modulo sur une puissance de deux : pas de biais de distribution. */
        sortie[i] = ALPHABET[esp_random() % ALPHABET_TAILLE];
    }
    sortie[SECRETS_LONGUEUR] = '\0';
}

/* Lit une cle en NVS dans `dst`. Retourne true si trouvee et non vide. */
static bool lire(nvs_handle_t h, const char *cle, char *dst, size_t taille) {
    size_t longueur = taille;
    if (nvs_get_str(h, cle, dst, &longueur) != ESP_OK) {
        return false;
    }
    return longueur > 1 && dst[0] != '\0';
}

static bool ecrire(nvs_handle_t h, const char *cle, const char *valeur) {
    esp_err_t err = nvs_set_str(h, cle, valeur);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "ecriture NVS '%s' : %s", cle, esp_err_to_name(err));
        return false;
    }
    return true;
}

esp_err_t secrets_demarrer(void) {
    if (s_charge) {
        return ESP_OK;
    }

    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_ESPACE, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        /* Sans NVS on ne peut rien garantir : mieux vaut un mot de passe
           volatil qu'un boitier qui refuse de demarrer. Les pots devront etre
           reappaires au redemarrage. */
        ESP_LOGE(TAG, "NVS indisponible (%s) : secret volatil", esp_err_to_name(err));
        generer(s_mqtt);
        s_premier = true;
        s_charge = true;
        return err;
    }

    bool a_mqtt = lire(h, CLE_MQTT, s_mqtt, sizeof(s_mqtt));
    bool a_admin = lire(h, CLE_ADMIN, s_admin, sizeof(s_admin));

    bool cree = false;
    if (!a_mqtt) {
        generer(s_mqtt);
        a_mqtt = ecrire(h, CLE_MQTT, s_mqtt);
        cree = true;
    }
    /* Le code d'administration est cree au premier demarrage, comme le mot de
       passe MQTT : un boitier neuf n'est jamais ouvert en ecriture. Il n'est
       revele qu'a travers le geste physique sur le bouton (voir http_server.c),
       jamais dans le journal -- meme regle que pour le mot de passe MQTT. */
    if (!a_admin) {
        generer(s_admin);
        a_admin = ecrire(h, CLE_ADMIN, s_admin);
        cree = true;
    }

    if (cree && nvs_commit(h) != ESP_OK) {
        /* Sans commit la valeur est perdue au reboot : les pots seraient
           reappaires a chaque coupure, sans explication. */
        ESP_LOGE(TAG, "commit NVS echoue : le secret ne survivra pas au redemarrage");
    }

    s_premier = cree;
    s_charge = true;
    nvs_close(h);

    if (cree) {
        /* On ne journalise JAMAIS la valeur. Seulement le fait qu'elle existe,
           et sa longueur : une longueur inattendue signale une NVS corrompue
           sans rien divulguer. */
        ESP_LOGW(TAG, "mot de passe MQTT cree (%u car.)", (unsigned)strlen(s_mqtt));
    } else {
        ESP_LOGI(TAG, "secrets charges depuis la NVS");
    }
    return ESP_OK;
}

const char *secrets_mqtt_passe(void) {
    return s_mqtt[0] ? s_mqtt : NULL;
}

const char *secrets_mqtt_utilisateur(void) {
    /* Non secret : un nom d'utilisateur MQTT n'a de valeur que couple au mot
       de passe. Le garder ici evite une seconde source de verite. */
    return "drizzle";
}

const char *secrets_admin_cle(void) {
    return s_admin[0] ? s_admin : NULL;
}

esp_err_t secrets_admin_definir(const char *cle) {
    /* 8 caracteres au minimum : en dessous, un code se devine en quelques
       secondes depuis le reseau local, et cette protection ne protegerait
       plus rien tout en donnant le sentiment du contraire. */
    if (cle == NULL || strlen(cle) < 8 || strlen(cle) > SECRETS_LONGUEUR) {
        return ESP_ERR_INVALID_ARG;
    }
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_ESPACE, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    if (!ecrire(h, CLE_ADMIN, cle)) {
        nvs_close(h);
        return ESP_FAIL;
    }
    err = nvs_commit(h);
    nvs_close(h);
    if (err != ESP_OK) {
        return err;
    }
    /* La valeur n'est pas journalisee : la regle vaut aussi quand c'est
       l'utilisateur qui la choisit. */
    snprintf(s_admin, sizeof(s_admin), "%s", cle);
    return ESP_OK;
}

bool secrets_premier_demarrage(void) {
    return s_premier;
}

esp_err_t secrets_effacer(void) {
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_ESPACE, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    nvs_erase_key(h, CLE_MQTT);
    nvs_erase_key(h, CLE_ADMIN);
    /* L'ancienne cle du jeton web est effacee aussi : un boitier deja utilise
       ne doit pas garder un secret qui ne sert plus a rien. */
    nvs_erase_key(h, "jeton_web");
    err = nvs_commit(h);
    nvs_close(h);

    s_mqtt[0] = '\0';
    s_admin[0] = '\0';
    s_charge = false;
    return err;
}
