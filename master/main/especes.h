#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

/**
 * Catalogue des especes. Le client ne choisit qu'une chose : l'espece.
 * Elle determine les deux seuils et tout le conseil affiche.
 *
 * Regle de compatibilite : un id ne doit JAMAIS etre reattribue ni renumerote.
 * Il est stocke en NVS et envoye sur le reseau ; le changer d'un build a
 * l'autre ferait changer d'espece tous les pots deja installes.
 */

/** Besoin en eau, du plus econome au plus exigeant. Sert de tri dans
 *  l'interface et de garde-fou : une plante de profil rare ne doit jamais
 *  recevoir le meme arrosage qu'une plante assoiffee. */
typedef enum {
    EAU_RARE = 0,      /* cactus, succulentes : laisser secher longuement */
    EAU_FAIBLE = 1,    /* plante grasse : secher entre deux arrosages */
    EAU_MODERE = 2,    /* plante verte classique */
    EAU_FREQUENT = 3,  /* fougere, plantes de sous-bois humide */
    EAU_CONSTANT = 4,  /* jamais secher : terre toujours fraiche */
} profil_eau_t;

/** Exposition lumineuse. Determine la consommation reelle : une plante a
 *  l'ombre boit moitie moins que la meme plante au soleil. */
typedef enum {
    LUMIERE_OMBRE = 0,
    LUMIERE_MI_OMBRE = 1,
    LUMIERE_LUMIERE_INDIRECTE = 2,
    LUMIERE_SOLEIL = 3,
} lumiere_t;

typedef struct {
    uint8_t     id;
    const char *nom;            /* cle stable, sans accent, utilisee dans l'API */
    const char *libelle;        /* texte affiche a l'utilisateur */
    uint16_t    seuil_arrosage; /* % d'humidite EN DESSOUS duquel on arrose */
    uint16_t    seuil_arret;    /* % d'humidite AU DESSUS duquel on arrete */
    profil_eau_t profil;
    lumiere_t   lumiere;
    bool        craint_sur_arrosage; /* pourriture racinaire : c'est ce qui tue
                                        la majorite des plantes d'interieur */
    const char *conseil;        /* une phrase, affichee sous le nom */
} espece_t;

/** Nombre d'especes du catalogue. */
uint8_t especes_nombre(void);

/** Lit une espece par id. ESP_ERR_NOT_FOUND si l'id n'existe pas. */
esp_err_t especes_lire(uint8_t id, const char **nom, uint16_t *seuil_arrosage,
                       uint16_t *seuil_arret);

/** Lit la fiche complete. ESP_ERR_NOT_FOUND si l'id n'existe pas. */
esp_err_t especes_fiche(uint8_t id, const espece_t **fiche);

/** Retrouve un id a partir du nom stable. Retourne true si trouve. */
bool especes_trouver(const char *nom, uint8_t *id);

/** Nom lisible d'un profil d'eau, en francais. */
const char *especes_profil_nom(profil_eau_t profil);

/** Nom lisible d'une exposition, en francais. */
const char *especes_lumiere_nom(lumiere_t lumiere);

/** Remplit une pot_config_t a partir d'une espece, en gardant l'intervalle
    de reveil courant. ESP_ERR_NOT_FOUND si l'espece est inconnue. */
esp_err_t especes_appliquer(uint8_t id, uint32_t intervalle_reveil_s,
                            void *pot_config);
