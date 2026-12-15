#pragma once

/* Contrat du noeud envers le reste du firmware.
 *
 * Le noeud dort en sommeil profond entre deux mesures : tout ce qui a besoin de
 * rester eveille un moment doit le DIRE, sinon le sommeil coupe l'operation en
 * cours.
 *
 * Cas concret et seule raison d'etre de cette fonction : la pompe. Un arrosage
 * de 8 s interrompu par un reveil de sommeil ne reprend pas, et la plante recoit
 * une fraction de ce qui a ete decide -- sans alerte, puisque du point de vue du
 * maitre la commande a bien ete envoyee.
 *
 * Regle du projet, non negociable : le noeud ne dort JAMAIS pendant qu'une pompe
 * tourne (AGENTS.md).
 */

/**
 * Interdit le sommeil pendant `duree_ms` a partir de maintenant.
 *
 * A appeler au demarrage de chaque arrosage, avec la duree de l'arrosage plus
 * une marge. Les appels se cumulent : seule l'echeance la plus lointaine compte.
 */
void noeud_garder_eveille(int duree_ms);
