#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "esp_netif.h"

/*
 * Connexion au Wi-Fi de la maison, en mode station.
 *
 * Les identifiants viennent du provisioning SoftAP (composant arrosage_prov) :
 * ils sont lus en NVS a chaque demarrage, jamais compiles dans le binaire.
 */

#define WIFI_STA_TIMEOUT_MS   20000   /* au-dela : on rend la main en echec */

typedef enum {
    WIFI_STA_CONNECTE = 0,        /* IP obtenue */
    WIFI_STA_PAS_DE_CONFIG,       /* jamais provisionne */
    WIFI_STA_MOT_DE_PASSE,        /* identifiants refuses par la box */
    WIFI_STA_INTROUVABLE,         /* SSID absent de la portee */
    WIFI_STA_TIMEOUT,             /* ni connecte ni refuse dans le delai */
} wifi_sta_resultat_t;

/**
 * Se connecte au Wi-Fi enregistre et attend l'obtention d'une adresse IP.
 *
 * Bloquant, jusqu'a WIFI_STA_TIMEOUT_MS. Initialise esp_netif et la boucle
 * d'evenements si ce n'est pas deja fait.
 *
 * Apres un echec, la fonction remet la carte en etat propre : on peut la
 * rappeler sans redemarrer.
 */
wifi_sta_resultat_t wifi_sta_connecter(void);

/** Adresse IP obtenue, ou NULL si non connecte. Valide apres un succes. */
const char *wifi_sta_ip(void);

/** Nom du Wi-Fi enregistre, ou chaine vide si non provisionne. */
const char *wifi_sta_ssid(void);

/** Sert au diagnostic : code d'echec du driver, 0 si aucun. */
uint8_t wifi_sta_derniere_erreur(void);

/** Deconnecte et libere le driver. A appeler avant de passer en mode AP. */
void wifi_sta_arreter(void);
