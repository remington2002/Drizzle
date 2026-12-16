#include "http_etat.h"

#include <stdio.h>
#include <string.h>

#include "cJSON.h"
#include "decide.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "index_especes.h"
#include "horloge.h"
#include "journal.h"
#include "json.h"
#include "reglages.h"
#include "maj.h"
#include "master.h"
#include "pots.h"

/* Table des pots du maitre : le seule etat que plusieurs modules partagent.
 *
 * POURQUOI ELLE EST PUBLIQUE (etat_pots / etat_nb_pots / etat_verrou)
 *
 * Les handlers HTTP la lisent champ par champ, sous verrou, une trentaine de
 * fois. Passer par des accesseurs serait plus propre -- mais aucun test ne
 * couvre ces handlers, et reprendre trente-cinq sites sans filet, sur un
 * boitier qui fonctionne, c'est du risque pour du vocabulaire. Le choix est
 * assume et date : quand les handlers auront des tests, la table deviendra
 * privee.
 *
 * Ce qui compte des maintenant : l'etat vit dans UN fichier, sous UN verrou, et
 * le prefixe s_ (reserve au statique) ne le masque plus.
 */

/* La table, son compte et le verrou qui la protege : une seule definition,
   dans le fichier qui la possede. */
pot_t etat_pots[MAX_POTS];
int etat_nb_pots = 0;
SemaphoreHandle_t etat_verrou = NULL;

/* Une seule fonction decide, et elle interroge toujours le verrou de mise a
   jour. Deux appels a decide_action avec un booleen en dur, c'est la porte
   ouverte a un oubli : c'est exactement comme ca que le garde-fou a dormi
   jusqu'ici. */
pot_t *etat_pot_ou_creer(const char *nom) {
    for (int i = 0; i < etat_nb_pots; i++) {
        if (strcmp(etat_pots[i].nom, nom) == 0) {
            return &etat_pots[i];
        }
    }
    if (etat_nb_pots >= MAX_POTS) {
        return NULL;
    }
    pot_t *p = &etat_pots[etat_nb_pots++];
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

action_t action_pour(const pot_t *p) {
    if (!p->configure || p->humidite_lissee < 0) {
        return ACTION_RIEN;
    }
    return decide_action(&p->cfg, (uint8_t)p->humidite_lissee, maj_arrosage_verrouille());
}

/* Recalcule l'action de tous les pots. Un verrou qui ne prend effet qu'a la
   mesure suivante (2 s, mais 2 s de trop) laisserait une pompe demarrer apres
   l'annonce de l'arret. */
void recalculer_actions(void) {
    xSemaphoreTake(etat_verrou, portMAX_DELAY);
    for (int i = 0; i < etat_nb_pots; i++) {
        etat_pots[i].action = action_pour(&etat_pots[i]);
    }
    xSemaphoreGive(etat_verrou);
}


esp_err_t etat_maj(const char *nom, int humidite, int brut, int humidite_lissee, int brut_lisse,
                   bool arrosage) {
    if (nom == NULL || etat_verrou == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (xSemaphoreTake(etat_verrou, pdMS_TO_TICKS(100)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    pot_t *p = etat_pot_ou_creer(nom);
    if (p == NULL) {
        xSemaphoreGive(etat_verrou);
        return ESP_ERR_NO_MEM;
    }
    /* Retour apres une vraie coupure : c'est l'evenement qu'on veut retrouver
       dans le journal trois semaines plus tard. Sous 5 min, ce n'est pas une
       panne, et journaliser a chaque hoquet userait la flash pour rien. */
    if (p->vu_ms != 0 && (esp_timer_get_time() / 1000 - p->vu_ms) > 5 * 60 * 1000) {
        journal_noter("%s ne repondait plus depuis %d min", p->nom,
                      (int)((esp_timer_get_time() / 1000 - p->vu_ms) / 60000));
    }

    /* humidite < 0 = le pot parle mais sa sonde est muette. On journalise la
       bascule une seule fois : un fil debranche publierait sinon une ligne
       toutes les deux secondes. */
    bool hs = (humidite < 0);
    if (hs != p->sonde_hs) {
        journal_noter("%s : %s", p->nom, hs ? "sonde muette (fils ?)" : "sonde revenue");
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

    xSemaphoreGive(etat_verrou);
    return ESP_OK;
}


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
int boitier_json(char *dest, size_t taille) {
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
                     reglages_maj_auto() ? "true" : "false", (unsigned)reglages_maj_jours(),
                     (unsigned)reglages_maj_heure(), (long long)maj_derniere_verification_s(),
                     dispo_json, maj_version_distante(),
                     maj_installation_en_cours() ? "true" : "false", erreur_json,
                     maj_arrosage_verrouille() ? "true" : "false", raison_json);
    if (n <= 0 || n >= (int)taille) {
        return 0;
    }
    return n;
}
