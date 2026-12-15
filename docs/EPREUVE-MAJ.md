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

Depuis la 0.2.5, l'installation est automatique : l'épreuve se fait donc avec
une vraie release, pas avec des routes de test.

1. **Publier une version** avec `tools/publier_release.py`. Le boîtier doit
   être sur la version précédente.

2. **Vérifier que le boîtier la voit** :
   `curl -X POST "http://<maitre>/api/reglages?action=maj"` puis
   `GET /api/reglages` → `"dispo":"vX.Y.Z"`. Compter une minute : l'API GitHub
   sert la version précédente juste après une publication (cache).

3. **Déclencher** :
   `curl -X POST "http://<maitre>/api/reglages?action=maj_installer"`
   → `"installation lancee : l'arrosage est suspendu"`.

4. **Vérifier immédiatement** que `arrosage.verrouille` vaut `true` et que
   `maj.installation.en_cours` vaut `true`. Une pompe ne doit pas pouvoir
   démarrer.

5. **Attendre le redémarrage** (une vingtaine de secondes) puis vérifier dans
   `GET /api/reglages` que `version` est bien la nouvelle.

6. **Lire le journal** — les cinq lignes doivent y être, dans cet ordre :

   ```
   version vX.Y.Z disponible (installee : X.Y.Z-1)
   installation de la version vX.Y.Z
   arrosage suspendu : installation en cours
   version vX.Y.Z installee, redemarrage
   mise a jour X.Y.Z confirmee (reseau ok)
   ```

   La dernière est la plus importante : sans elle, le rollback du bootloader
   ramène l'ancienne version au redémarrage suivant. Installation réussie,
   version disparue, aucune trace.

7. **Vérifier qu'aucun arrosage n'a eu lieu pendant l'épreuve** : aucune ligne
   d'arrosage entre « suspendu » et « confirmee ».

Si l'étape 4 ou 7 échoue, la version ne se publie pas. Pas de dérogation.

## Ce qui reste à faire quand la pompe existera

Le verrou est aujourd'hui côté maitre. Quand le MOSFET sera monté, le nœud
devra **aussi** refuser de démarrer une pompe s'il a une mise à jour en
attente (`esp_ota_get_next_update_partition` non nulle), et couper la pompe
avant de redémarrer pour flasher. Les deux verrous sont nécessaires : le
maître décide, le nœud ne peut pas être pris en défaut s'il est seul.
