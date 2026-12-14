#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

/*
 * Publication des mesures vers le maitre, en MQTT.
 *
 * Topic : drizzle/pot/<nom>/mesure
 * Charge utile JSON : {"humidite":62,"brut":2504,"arrosage":false}
 *
 * Le maître adresse est decouvert par mDNS ou fixe dans la configuration.
 */

#define MQTT_UTILISATEUR   "drizzle"
#define MQTT_PORT_DEFAUT   1883

/* Le mot de passe MQTT n'est PAS compile ici : un #define se lirait avec
   `strings` sur le .bin publie. Le pot le recoit du maitre a l'appairage et
   le garde dans sa NVS. Tant qu'il ne l'a pas, il ne publie pas -- mais il
   continue de mesurer et d'arroser sur ses seuils locaux. */

/* Intervalle minimum entre deux publications.
   Un pot deregle qui publierait en rafale remplirait la memoire du maitre :
   1 s suffit largement pour une humidite de terre, qui ne bouge pas d'un
   pouceme en une seconde. */
#define MQTT_INTERVALLE_MINI_MS  1000

/**
 * Se connecte au broker du maitre et publie les mesures.
 *
 * Non bloquant pour l'arrosage : si le maitre est injoignable, le pot continue
 * de mesurer et d'arroser sur ses seuils locaux, et retente plus tard.
 *
 * @param hote adresse IP du maitre, ex "192.168.1.100"
 * @return ESP_OK si le client a pu etre cree et demarre
 */
esp_err_t mqtt_noeud_demarrer(const char *hote);

/**
 * Publie une mesure. Sans effet si le client n'est pas connecte.
 *
 * QoS 0 volontairement : une mesure perdue n'a aucune importance, la suivante
 * arrive 2 secondes plus tard. En QoS 1, chaque message non acquitte reste en
 * file dans le broker, et un pot bavard finirait par saturer la RAM du maitre.
 *
 * @param humidite pourcentage 0-100, ou -1 si inconnu
 * @param brut     valeur ADC brute
 * @param arrosage vrai si la pompe tourne
 */
void mqtt_noeud_publier(int humidite, int brut, int humidite_lissee, int brut_lisse,
                        bool arrosage);

/** Vrai si la connexion au maitre est etablie. */
bool mqtt_noeud_connecte(void);

/**
 * Mot de passe MQTT du pot, lu dans sa NVS (recu du maitre a l'appairage).
 *
 * @return la chaine, ou NULL si le pot n'est pas encore appaire.
 *         Ne jamais journaliser le resultat.
 */
const char *mqtt_noeud_mot_de_passe(void);

/**
 * Enregistre le mot de passe recu du maitre. A appeler une fois a l'appairage,
 * puis redemarrer le client MQTT pour qu'il en tienne compte.
 *
 * @return ESP_OK si la valeur est persistee en NVS
 */
esp_err_t mqtt_noeud_definir_mot_de_passe(const char *mdp);

/**
 * Demande le mot de passe au maitre, puis s'abonne a la reponse.
 *
 * A appeler sur un geste physique (appui sur le bouton du pot). Le maitre ne
 * repond que si quelqu'un vient d'appuyer sur SON bouton : sans ca, n'importe
 * quel appareil du reseau obtiendrait le secret en le demandant.
 *
 * Le pot doit deja etre connecte au broker. Or le broker refuse une connexion
 * sans mot de passe... c'est pourquoi la demande part sur une connexion
 * ANONYME de courte duree, autorisee uniquement pour ce topic.
 *
 * @return ESP_OK si la demande a pu etre envoyee
 */
esp_err_t mqtt_noeud_demander_appairage(void);

/** Vrai si le pot possede un mot de passe MQTT utilisable. */
bool mqtt_noeud_appaire(void);