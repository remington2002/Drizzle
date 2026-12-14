#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

/*
 * Provisioning par point d'acces : l'utilisateur se connecte au Wi-Fi du
 * boitier depuis son telephone, une page s'ouvre, il saisit le SSID et le mot
 * de passe de sa box. Rien n'est compile dans le firmware : aucun secret dans
 * le depot, et le meme binaire sert chez tout le monde.
 */

#define PROV_AP_PREFIXE     "Drizzle"
#define PROV_MAX_SSID       32
#define PROV_MAX_PASS       64
#define PROV_PORT_HTTP      80
#define PROV_TIMEOUT_S      600    /* l'AP se coupe apres 10 min sans configuration */

typedef struct {
    bool provisionne;               /* true si un SSID est deja enregistre */
    char ssid[PROV_MAX_SSID + 1];
} prov_etat_t;

/* Un reseau Wi-Fi trouve lors du scan. */
typedef struct {
    char ssid[PROV_MAX_SSID + 1];
    int8_t rssi;                    /* force du signal, en dBm (plus haut = mieux) */
    uint8_t authmode;               /* 0 = ouvert */
} prov_reseau_t;

#define PROV_SCAN_MAX  30

/**
 * Scanne les reseaux alentour.
 *
 * Le boitier reste en point d'acces pendant le scan (mode APSTA) : la page
 * ouverte sur le telephone ne se coupe pas. Le scan prend 2 a 4 secondes.
 *
 * @param liste  tableau de PROV_SCAN_MAX entrees, rempli par ordre de signal
 *               decroissant
 * @return nombre de reseaux trouves (0 a PROV_SCAN_MAX), ou negatif en cas d'erreur
 */
int prov_scanner(prov_reseau_t *liste, int max);

/**
 * Serialise la liste en JSON : {"reseaux":[{"s":"nom","r":-64,"o":1},...]}.
 * Fonction pure, testable sur PC.
 *
 * @return longueur ecrite, ou -1 si le tampon est trop petit
 */
int prov_scan_vers_json(const prov_reseau_t *liste, int n,
                        char *sortie, size_t taille);

/**
 * Nom du boitier, derive de son adresse MAC : "Arrosage-Pot-XXXX".
 *
 * Une seule source pour le SSID du point d'acces ET le nom sur le reseau :
 * deux pots portant le meme nom dans la liste des Wi-Fi seraient impossibles
 * a distinguer, et l'utilisateur doit retrouver le meme nom partout.
 *
 * @param dest  tampon d'au moins PROV_NOM_TAILLE octets
 * @param taille taille du tampon
 * @return ESP_OK, ou ESP_ERR_INVALID_SIZE si le tampon est trop petit
 */
esp_err_t prov_nom_boitier(char *dest, size_t taille);

#define PROV_NOM_TAILLE  32

/* Note : il n'y a plus de code d'acces sur la page de configuration.
   L'ouverture de l'AP par un geste sur le bouton en tient lieu : une fois
   l'AP ouvert, la seule action possible est de saisir un Wi-Fi. */

/* Nombre d'essais errones avant blocage temporaire de la page. */
#define PROV_ESSAIS_MAX  5
/* Duree du blocage, en secondes, une fois PROV_ESSAIS_MAX atteint. */
#define PROV_BLOCAGE_S   300

/**
 * Demarre le point d'acces et le serveur de configuration.
 *
 * Le SSID diffuse est "<prefixe>-<6 derniers hex de la MAC>", sans mot de passe :
 * il doit rester simple a trouver depuis un telephone. La page servie est
 * servie en HTTP simple ; le mot de passe Wi-Fi saisi est stocke en NVS et
 * jamais journalise.
 *
 * @param prefixe  prefixe du SSID, "arrosage" si NULL
 */
esp_err_t prov_demarrer(const char *prefixe);

/** Arrete l'AP et le serveur. A appeler avant de passer en mode station. */
esp_err_t prov_arreter(void);

/** Lit le Wi-Fi enregistre. Retourne ESP_ERR_NOT_FOUND si jamais configure. */
esp_err_t prov_lire_wifi(char *ssid, size_t taille_ssid,
                         char *pass, size_t taille_pass);

/** Efface le Wi-Fi enregistre : le boitier redemandera au prochain demarrage. */
esp_err_t prov_effacer_wifi(void);

/** Renseigne l'etat courant (provisionne ou non, SSID configure). */
esp_err_t prov_etat(prov_etat_t *etat);

/**
 * Valide une paire SSID/mot de passe saisie par l'utilisateur.
 *
 * Fonction pure, sans effet de bord : c'est elle que les tests host exercent.
 *
 * @return ESP_OK, ESP_ERR_INVALID_ARG si vide ou trop long,
 *         ESP_ERR_INVALID_SIZE si le SSID depasse 32 octets ou le mot de passe 63.
 */
esp_err_t prov_valider(const char *ssid, const char *pass);

/**
 * Informations a afficher sur la page de configuration, en plus du formulaire
 * Wi-Fi.
 *
 * Sert au maitre : son jeton d'interface est genere au premier demarrage et
 * n'existe que dans sa NVS. Sans affichage, l'utilisateur ne pourrait le
 * connaitre qu'avec un cable serie -- ce qui n'est pas un produit vendable.
 *
 * Ne jamais y mettre un secret que l'utilisateur n'a pas besoin de connaitre.
 */
esp_err_t prov_definir_info(const char *titre, const char *valeur);

/**
 * Le portail peut-il s'ouvrir maintenant ?
 *
 * Faux pendant un arrosage ou une ecriture de flash : couper la radio au
 * milieu d'une ecriture d'image laisse le boitier sur une image a moitie
 * ecrite, donc non demarrable.
 */
bool prov_portail_possible(void);

/** Demande l'ouverture du portail depuis une tache de fond. La boucle
    principale la consomme et fait le changement de mode Wi-Fi elle-meme. */
void prov_demander_portail(void);

/** Pose le drapeau qui force le portail au prochain demarrage.
 *  Persiste en NVS : un redemarrage ne doit pas annuler la demande. */
esp_err_t prov_forcer_portail(void);

/** Efface le drapeau de forcage. A appeler une fois le portail ouvert, sinon
 *  le boitier y retournerait a chaque demarrage. */
esp_err_t prov_forcage_consomme(void);

/** Vrai si le portail doit s'ouvrir d'office au demarrage. */
bool prov_portail_force(void);

/** Vrai si une ouverture a ete demandee et pas encore traitee. */
bool prov_portail_est_demande(void);

/** Efface la demande une fois traitee. */
void prov_portail_consommer_demande(void);

