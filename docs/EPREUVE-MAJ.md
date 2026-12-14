# Épreuve obligatoire avant toute mise à jour

Règle posée par Rémy : **tous les arrosages s'arrêtent au déclenchement d'une
mise à jour**, et **chaque future mise à jour est éprouvée de cette façon**.

Ce n'est pas une précaution de principe. Un pot qui arrose redémarre en plein
cycle : la pompe reste alimentée, le sol est noyé, et rien ne le signale — la
plante meurt de trop d'eau, ce qui est exactement ce que ce projet doit
empêcher. Une mise à jour qui noie une plante est pire qu'une mise à jour
absente.

## Ce que fait le firmware

- `maj_verrouiller_arrosage(true, raison)` suspend l'arrosage de **tous** les
  pots, journalise l'événement, et affiche un bandeau « Arrosage suspendu :
  mise à jour en cours » sur la page des pots.
- `decide_action()` reçoit ce verrou à chaque appel : `ACTION_SKIP_MAJ` passe
  avant « le sol est sec ». Un sol très sec pendant une mise à jour n'ouvre
  pas de pompe.
- Le verrou est levé par `maj_verrouiller_arrosage(false, NULL)` quand
  l'installation est terminée, et seulement là.

`tools/verifier_regles.py` refuse une release si un appel à `decide_action`
passe un booléen en dur, ou si du code de flash existe sans poser le verrou.
C'est ce contrôle qui empêche la régression : le 2026-12-15, le garde-fou
existait dans `decide.c` depuis des semaines et dormait, parce que les deux
appelants passaient `false`.

## L'épreuve, à refaire à chaque version

Sur les cartes réelles, maitre sur son port, un pot appairé :

1. **Mettre un pot en situation d'arroser.** Lui donner une espèce exigeante
   (ou un sol franchement sec) jusqu'à ce que `GET /api/etat` réponde
   `"action":"arrose"`.

2. **Déclencher la mise à jour.**
   `curl -X POST "http://<maitre>/api/reglages?action=maj_debut"`

3. **Vérifier trois choses, tout de suite :**
   - `GET /api/etat` → `"action":"skip"` sur **tous** les pots ;
   - `GET /api/reglages` → `"arrosage":{"verrouille":true,...}` ;
   - la page des pots affiche le bandeau « Arrosage suspendu ».
   - et physiquement : **aucune pompe ne tourne** (à l'oreille, ou main sur le
     tuyau). C'est le seul contrôle qui compte vraiment.

4. **Attendre la fin de l'installation**, puis :
   `curl -X POST "http://<maitre>/api/reglages?action=maj_fin"`

5. **Vérifier le retour** : `"action":"arrose"` revient sur le pot qui en a
   besoin, le bandeau disparaît, et le journal contient deux lignes :
   `arrosage suspendu : mise a jour en cours` puis `arrosage rendu`.

6. **Vérifier qu'aucun arrosage n'a eu lieu pendant l'épreuve** : le journal ne
   doit contenir aucun cycle d'arrosage entre les deux lignes ci-dessus.

Si l'étape 3 échoue, la version ne se publie pas. Pas de dérogation, pas de
« c'est juste un correctif » : le mécanisme est le même pour tous.

## Ce qui reste à faire quand la pompe existera

Le verrou est aujourd'hui côté maitre. Quand le MOSFET sera monté, le nœud
devra **aussi** refuser de démarrer une pompe s'il a une mise à jour en
attente (`esp_ota_get_next_update_partition` non nulle), et couper la pompe
avant de redémarrer pour flasher. Les deux verrous sont nécessaires : le
maître décide, le nœud ne peut pas être pris en défaut s'il est seul.
