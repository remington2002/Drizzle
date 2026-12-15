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

## 0.2.5 — 2026-12-15

- **La vraie cause de l'échec d'installation : le tampon de requête, pas celui
  de réponse.** `esp_http_client` a deux tampons de 512 octets par défaut :
  `buffer_size` pour lire les en-têtes reçus, `buffer_size_tx` pour écrire la
  ligne de requête. Après la redirection de GitHub, cette ligne contient l'URL
  signée d'`objects.githubusercontent.com`, longue de plusieurs centaines de
  caractères : elle déborde de `buffer_size_tx` et le client abandonne avec
  « Out of buffer » — message identique dans les deux cas, ce qui m'a fait
  corriger le mauvais tampon en 0.2.4. Les deux sont maintenant dimensionnés.

## 0.2.4 — 2026-12-15

- **L'installation automatique fonctionne.** L'échec de la 0.2.1 n'était pas un
  problème de TLS mais de mémoire d'en-têtes : `esp_http_client` garde 512
  octets par défaut pour les en-têtes de réponse, et la redirection de GitHub
  vers `objects.githubusercontent.com` en envoie près de 900. Le message rendu
  était « Failed to open HTTP connection: ESP_FAIL » — sans rapport apparent
  avec un tampon trop petit, ce qui a coûté deux versions de diagnostic.
  Tampon porté à 4 096 octets.
- Les traces de diagnostic de la 0.2.3 sont retirées.

## 0.2.3 — 2026-12-15

- Diagnostic de l'échec de connexion OTA : traces esp-tls, HTTP_CLIENT et
  mbedtls activées pendant la tentative, pour lire la vraie cause au lieu de
  la deviner.

## 0.2.2 — 2026-12-15

- Version d'épreuve : l'installation automatique a échoué en 0.2.1 sur
  « Failed to open HTTP connection », sans autre explication. Cette version
  ajoute la trace de la connexion TLS et du tas disponible, pour diagnostiquer
  au lieu de deviner.

## 0.2.1 — 2026-12-15

- **Aucun changement de comportement.** Cette version existe pour éprouver
  l'installation automatique sur les cartes réelles, selon la procédure
  `docs/EPREUVE-MAJ.md` : un boîtier en 0.2.0 doit se mettre à jour seul vers
  0.2.1, suspendre l'arrosage pendant l'écriture, revenir avec la bonne version,
  confirmer son image et rendre l'arrosage. Une chaîne de mise à jour qu'on
  n'éprouve pas est une chaîne qu'on découvre cassée chez le client.

## 0.2.0 — 2026-12-15

- **Le maître installe ses mises à jour.** Jusqu'ici il savait qu'une version
  existait et s'arrêtait là ; le bouton « Installer » de la page Réglages
  télécharge le binaire publié, l'écrit dans l'autre slot, redémarre et revient
  en nouvelle version.
- L'**arrosage est suspendu avant le premier octet téléchargé**, pas après :
  une pompe qui démarre pendant l'écriture de la flash noie la plante.
- Si l'installation échoue, l'arrosage est **rendu** et l'erreur est écrite au
  journal et affichée : une mise à jour ratée ne doit pas laisser le jardin
  en jachère.
- L'image est **confirmée valide** dès que le réseau répond. Sans cet appel, le
  rollback du bootloader ramenait l'ancienne version au redémarrage suivant —
  l'installation réussissait puis la version disparaissait, sans un mot.
- L'URL du binaire est construite à partir du tag, jamais lue dans la réponse
  de GitHub : la convention `drizzle-maitre-<version>.bin` est tenue par le
  script de publication, et le firmware n'a pas à garder 10 Ko de JSON pour
  retrouver un nom de fichier.

## 0.1.2 — 2026-12-15

- **La détection de mise à jour ne dépend plus de la taille de la réponse.**
  Elle lisait au maximum 8 Ko de la réponse GitHub et l'analysait comme un JSON
  complet. La release 0.1.1 en pesait 10 596 : la réponse était coupée en plein
  milieu, l'analyse échouait, et le maître annonçait « à jour » alors qu'une
  version plus récente existait — sans rien journaliser. Le tag est maintenant
  extrait au fil de l'eau, et une réponse illisible est écrite au journal.
  Une mise à jour qu'on ne voit pas est la pire des pannes : elle est silencieuse.

## 0.1.1 — 2026-12-15

- **Les arrosages s'arrêtent au déclenchement d'une mise à jour.** Le garde-fou
  existait depuis le début dans la décision (`ACTION_SKIP_MAJ`) mais dormait :
  les deux appelants passaient `false` en dur. Il est branché sur un verrou
  porté par le maître, visible dans l'interface, et le journal garde trace de
  la suspension et de la reprise.
- Un sol sec n'est plus pris pour une sonde morte. La garde « sonde absente »
  juge maintenant par rapport à la calibration (25 % de marge, au moins 150
  comptes) au lieu d'un plancher fixe : avec une sonde dont le sec est en bas,
  la lecture la plus juste du moment était refusée.
- Le pot qui ne peut pas mesurer le dit (`humidité = -1`) : le maître distingue
  « plus de signal » (boîtier muet) de « sonde muette » (fils, alimentation).
- Le pot publie l'instantané et la moyenne 30 s : l'affichage suit la réalité,
  la décision garde son immunité au bruit. Fini les escaliers de 6 points.
- Catalogue : plus aucune espèce dans le boîtier, et une seule version affichée
  comme « à jour » l'est vraiment (GitHub comparé à la version installée).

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
