#pragma once

#include <stddef.h>

#include "esp_err.h"

/*
 * Decouverte du maitre sur le reseau local.
 *
 * Un pot ne peut pas demander une adresse IP a son utilisateur, et une adresse
 * gravee dans le firmware serait fausse des la premiere location DHCP expiree.
 * Le maitre ecoute donc sur un port UDP fixe. Un pot qui cherche envoie une
 * sonde en diffusion, le maitre repond, et le pot lit l'adresse de
 * l'expediteur : elle n'est jamais transportee dans le message, donc elle ne
 * peut pas etre fausse.
 *
 * Cout energetique : le maitre n'emet RIEN tant qu'on ne lui demande rien. Pas
 * d'annonce periodique, pas de tache qui reveille la radio toutes les 30 s.
 *
 * Confiance : n'importe qui sur le reseau local peut repondre « c'est moi le
 * maitre ». Sans consequence : l'authentification MQTT reste le vrai verrou.
 * Un imposteur ne connait pas le mot de passe du pot, donc il ne peut rien
 * recevoir ni faire arroser.
 */

#define DECOUV_PORTE 53317
#define DECOUV_MAGIC "DRIZZLE1"

/**
 * Maitre : ecoute les sondes et repond. Idempotent.
 *
 * A appeler une fois le reseau etabli. La tache ne consomme rien quand
 * personne ne cherche.
 */
esp_err_t decouverte_servir(void);

/**
 * Noeud : adresse du maitre, dans `hote` (presentation "192.168.0.0").
 *
 * Ordre de recherche :
 *   1. l'adresse memorisee, VERIFIEE par une sonde directe (400 ms) -- un bail
 *      DHCP peut avoir change depuis le dernier demarrage ;
 *   2. la diffusion, trois essais, 5 s au total ;
 *   3. l'adresse de banc de test si le firmware a ete compile avec
 *      -DDRIZZLE_MAITRE=..., sinon echec.
 *
 * @param hote   tampon d'au moins 16 octets
 * @param taille taille du tampon
 * @return ESP_OK si une adresse a ete trouvee, ESP_ERR_NOT_FOUND sinon
 */
esp_err_t decouverte_maitre(char *hote, size_t taille);

/**
 * Oublie l'adresse memorisee.
 *
 * Sert quand l'adresse connue ne repond plus : le prochain demarrage repartira
 * en diffusion au lieu de retenter une adresse morte.
 */
void decouverte_oublier(void);
