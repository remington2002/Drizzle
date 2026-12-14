# Journal des versions

Format : [SemVer](https://semver.org/lang/fr/). Le numéro vit dans
`components/arrosage_common/include/version.h`, et le tag Git doit lui
correspondre **exactement**, préfixé d'un `v` : version `0.1.0` → tag `v0.1.0`.
`tools/publier_release.py` refuse de publier si les deux divergent.

Ce que veut dire chaque chiffre, pour un objet qu'on pose chez quelqu'un et
qu'on ne peut pas aller réparer :

- **MAJEUR** — incompatible : un maître ne comprend plus ses pots, ou l'inverse.
  Une mise à jour casserait une installation existante.
- **MINEUR** — nouveau comportement, compatible : nouvelle page, nouvelle
  espèce, nouveau réglage. Les pots déjà configurés continuent d'arroser.
- **CORRECTIF** — rien de neuf, seulement plus juste : un bug, un seuil, un
  message. C'est le numéro qui doit bouger le plus souvent.

## Non publié

Rien pour l'instant.

## 0.1.0 — 2026-12-15

Première version publiable. Elle ne fait pas tout, mais ce qu'elle fait, elle
le fait sur de vraies cartes.

- **Maître** : portail Wi-Fi au premier démarrage, broker MQTT embarqué,
  interface web (Mes pots / Journal / Réglages), appairage d'un pot par deux
  gestes de 3 s, découverte réseau, journal persistant de 32 événements.
- **Pot** : mesure d'humidité, publication MQTT toutes les 2 s, LED d'état
  réseau, redécouverte du maître après un redémarrage de celui-ci.
- **Catalogue** : plus aucune espèce dans le boîtier. La recherche interroge
  un index publié par lettre, la fiche choisie est téléchargée une seule fois
  puis ses deux seuils sont copiés dans le pot. Un pot déjà configuré arrose
  sans réseau.
- **Mise à jour** : vérification programmée par jours cochés + heure, version
  installée et version publiée affichées séparément.
- **Connu et assumé** : la pompe n'est pas encore pilotée (MOSFET en commande),
  donc rien n'arrose ; les seuils du catalogue sont des points de départ, pas
  des vérités agronomiques ; la sonde résistive dérive et sera remplacée par
  une capacitive.
