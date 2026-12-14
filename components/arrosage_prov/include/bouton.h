#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

/**
 * Bouton BOOT : seul moyen d'ouvrir le portail de configuration.
 *
 * POURQUOI UN DOUBLE APPUI COURT, ET RIEN D'AUTRE
 *
 * La version precedente effacait le Wi-Fi sur un appui de 3 s au demarrage.
 * Ce geste est supprime, pour deux raisons :
 *
 *   1. Il est redondant. Reconfigurer par le portail ECRASE l'ancien reseau :
 *      c'est exactement ce que faisait l'effacement, sans rien detruire.
 *   2. Il est destructif sans confirmation. On maintient BOOT trois secondes
 *      pour tester si le bouton repond -- et le Wi-Fi a disparu.
 *
 * Le double appui est aussi la seule preuve d'identite qu'on ne peut pas voler
 * par le reseau : le boitier ne diffuse rien tant que personne n'est devant.
 */

#define BOUTON_GPIO             9

/** Deux appuis dont chacun dure au moins ce temps. En dessous, c'est un rebond
 *  de contact ou un effleurement, pas une intention. */
#define BOUTON_APPUI_MIN_MS     40

/** Intervalle maximum entre la fin du premier appui et le debut du second.
 *  Plus long, l'utilisateur a appuye deux fois par hasard, pas exprès. */
#define BOUTON_ENTRE_APPUIS_MS  600

/** Duree au-dela de laquelle un appui n'est plus "court" et ne peut donc plus
 *  faire partie d'un double appui. Sans cette borne, un appui long de 3 s
 *  etait compte comme premier appui, puis le doigt encore pose comme second :
 *  un geste d'appairage declenchait le portail. */
#define BOUTON_APPUI_MAX_MS     800

/** Configure la broche du bouton en entree avec tirage interne.
    Sur ces cartes BOOT est actif a l'etat bas. */
esp_err_t bouton_init(void);

/** Vrai si le bouton est enfonce a cet instant. */
bool bouton_appuye(void);

/**
 * Attend un double appui court, en bloquant.
 *
 * A appeler quand le boitier a besoin d'une action physique pour continuer :
 * premier demarrage sans Wi-Fi, ou portail referme apres echec. Sans cette
 * attente, un boitier neuf diffuserait son SSID en permanence -- visible par
 * tous les voisins, et attaquable sans jamais toucher le materiel.
 *
 * @param delai_max_ms duree maximale d'attente, 0 = sans limite.
 * @return true si un double appui a ete detecte.
 */
bool bouton_attendre_double(int delai_max_ms);

/**
 * Mesure un appui long (au moins duree_min_ms), en bloquant.
 *
 * Sert a l'appairage : un appui long sur le bouton du MAITRE ouvre la fenetre
 * pendant laquelle un pot peut demander son mot de passe. L'appui long est ici
 * volontaire : appairer est une action deliberee, pas quelque chose qu'on
 * declenche en effleurant un bouton.
 *
 * @param duree_min_ms duree minimale de l'appui
 * @param delai_max_ms attente maximale, 0 = sans limite
 * @return true si l'appui a depasse duree_min_ms
 */
bool bouton_attendre_long(int duree_min_ms, int delai_max_ms);

/**
 * Surveille le bouton en tache de fond : un double appui pendant le
 * fonctionnement normal ouvre le portail de configuration.
 *
 * Ne consomme presque rien : lecture d'une broche toutes les 20 ms, sans
 * interruption ni reveil de CPU.
 *
 * @return ESP_OK si la tache est demarree
 */
esp_err_t bouton_surveiller(void);
