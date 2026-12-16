# Où en est Drizzle

Une page, mise à jour à chaque étape. Si elle contredit le code, le code a
raison — alors corriger cette page.

## Le projet en une phrase

Un boîtier maître qui arrose tout seul des pots, sans Internet ni cloud :
l'utilisateur dit seulement **quelle plante** il a, le système choisit les
seuils et décide quand arroser.

## Ce qui marche aujourd'hui (vérifié sur les cartes)

| Fonction | État | Preuve |
|---|---|---|
| Le maître démarre, ouvre son portail, se connecte à la box | **marche** | page web répond sur son IP |
| Interface : Mes pots, Journal, Réglages | **marche** | trois vues, bascule testée |
| Mesure d'humidité sur le pot, publiée au maître | **marche** | 100 %, âge 0 s |
| Catalogue d'espèces : recherche + ajout | **marche** | index en ligne par lettre, fiche téléchargée au choix |
| Aucun catalogue dans le boîtier | **marche** | table compilée supprimée : −32 Ko de binaire, +75 Ko de RAM libre |
| Un pot garde son espèce et ses seuils après coupure | **marche** | redémarrage du maître → Aloe vera, `arrosage <10 %, arrêt >30 %` |
| Le pot retrouve le maître après un redémarrage de celui-ci | **marche** | republie dans les 8 s |
| Appairage d'un pot (mot de passe MQTT) | **marche** | gestes 3 s + 3 s, pot accepté par le broker |
| Le pot trouve le maître sans adresse écrite nulle part | **marche** | sonde UDP, journal du maître |
| Journal des événements, horodaté, survit à une coupure | **marche** | 32 entrées en NVS, heure locale |
| Réglages : mise à jour auto, appairage, Wi-Fi, catalogue | **marche** | interrupteur persisté, `GET/POST /api/reglages` |
| Vérification de mise à jour programmée | **marche** | une case par jour (L→D) + heure, déclenchement vérifié, jours décochés = aucune requête |
| LED d'état (même palette maître / pot) | **marche** | six états, définis par Rémy |
| Commande de la pompe | **impossible** | MOSFET pas encore monté |

## Ce qui bloque, dans l'ordre

1. **La pompe n'est pas branchée.** Le MOSFET IRLZ44N n'est pas en main. Tout
   le reste (mesure, décision, journal, appairage) tourne sans lui.
2. **La sonde en main est résistive** (Elecfreaks EF04027, 35 mA, s'oxyde dans
   la terre). Remplacer par une capacitive quand elle arrive : rien à changer
   au firmware, seuls les deux points de calibration sont à remesurer.
3. **Le point sec n'est pas mesuré** : les pourcentages restent relatifs tant
   que la calibration 2 points n'est pas faite.

## Prochaine action, une seule

Brancher la pompe (MOSFET) : c'est le seul chaînon qui manque pour que le
critère de réussite — trois pots, trois mois, zéro intervention — soit
testable pour de vrai.

## Dettes assumées, à traiter avant de vendre

- `POST /appairage` n'exige que la fenêtre ouverte : le mot de passe rendu est
  unique pour tout le parc. Un consentement par appareil (le nom demandeur
  affiché dans l'interface, accepter/refuser) et un mot de passe par pot
  règleraient les deux.
- OTA : la vérification existe, l'installation signée n'est pas écrite.
- Les nœuds ne dorment pas encore (publication toutes les 2 s).
- Chercher une espèce demande Internet : le catalogue n'est plus embarqué
  (décision Rémy : « en local on ne garde que les espèces définies pour chaque
  pot »). Un pot déjà configuré garde ses seuils et arrose sans réseau.
- **Changer le Wi-Fi du maître orpheline les pots** : ils gardent l'ancien
  réseau en mémoire et n'ont aucun moyen de l'apprendre. Correctif prévu : le
  maître annonce les nouveaux identifiants par MQTT avant de basculer, chaque
  pot les essaie avec retour arrière automatique, et le maître n'écrase son
  propre Wi-Fi qu'après confirmation.

## Ce qu'il ne faut pas faire

- **Ne jamais flasher COM5** (CH340) : ce n'est pas une carte Drizzle.
- Ne pas remettre de mot de passe en dur dans le code : tout est généré et
  stocké en NVS. C'est ce qui permet de publier le dépôt.
- Ne pas faire attendre une requête HTTP le temps d'un téléchargement TLS : le
  navigateur abandonne avant la fin (l'actualisation du catalogue passe par une
  tâche).
- Ne pas éditer le JavaScript de l'interface sans recharger la page pour
  vérifier : une apostrophe non échappée tue tout le script, et la page reste
  blanche sans aucune erreur visible côté serveur.

## Repères

- Maître : COM4, réseau `Drizzle-A1B2C3` (le vrai nom et l'adresse s'affichent
  sur le port série ; le suffixe vient de la MAC, il est donc propre à chaque
  carte)
- Pot : COM3, réseau `Drizzle-A1B2C3`
- Découverte du maître : UDP 53317 (`docs/decouverte.md`)
- Tests sans matériel : `tests/host/run.bat` (55 tests) + `python tools/verifier_catalogue.py`
  (les contrôles du catalogue ont suivi la donnée : elle vit dans le JSON, plus dans une table C)
- Dépôt public : `github.com/remington2002/Drizzle`

## Décisions en attente d'implémentation

- **Découverte des pots (carte « nouveau pot détecté » du mockup)** : à faire
  **après** l'installation OTA. Méthode retenue : scan Wi-Fi déclenché par un
  bouton, borné en durée, lancé dans une tâche de fond et interrogé par la page
  toutes les secondes (aucune requête en vol pendant le scan). Le maître passe
  en APSTA comme le fait déjà `arrosage_prov` : le point d'accès reste actif,
  la page reste joignable. Le mockup ne doit pas être pris pour la réalité :
  `docs/mockup-maitre.html` décrit une interface qui n'existe pas encore.

## Versionnement et publication

- La version vit dans `components/arrosage_common/include/version.h` ; le tag
  Git doit lui correspondre (`v0.1.0`), `tools/version.py --check` le vérifie.
- `tools/publier_release.py` publie : tests, catalogue, règles, secrets, build,
  empreintes, manifeste `drizzle-<v>.json`, tag, release. Il refuse de publier
  si une vérification échoue.
- Releases publiées : `v0.1.0`, `v0.1.1` (verrou d'arrosage), `v0.1.2`
  (détection de version qui ne dépend plus de la taille de la réponse).
  Le maître installé est en `0.1.2` et se dit « à jour » sur les trois.
## Sommeil du pot (fait)

Le pot ne publie plus toutes les 2 s en restant eveille : il se reveille toutes
les **5 minutes**, mesure huit fois en deux secondes, publie, puis dort.
Compte tenu de la radio qui ne s'eteignait jamais, c'est le poste de
consommation numero un du produit.

- **Verifie sur la carte** : deux mesures a 300 s d'ecart, valeur juste (96 %).
- **USB connecte = jamais de sommeil**, et c'est structurant : sur cette carte
  l'USB passe par l'USB-Serial-JTAG du C6, qui s'eteint en sommeil profond. Le
  port COM disparait alors de l'ordinateur -- plus de journal, plus de flash,
  plus d'appairage sans debrancher le cable. Un cable branche veut dire « banc
  de test » : mesure toutes les 2 s, port disponible en permanence.
- **Garde d'arrosage** : `noeud_garder_eveille(ms)` (node/main/noeud.h). La
  pompe l'appellera au demarrage de chaque arrosage. Tant qu'elle n'est pas
  cablee, personne ne l'appelle -- la garde existe, elle n'est pas contournee.
- **Cote maitre** : un pot muet l'est apres 15 min (trois reveils manques), et
  non plus 60 s. 60 s de silence est desormais son etat normal.

Reste a verifier : le comportement sur une alimentation sans donnees (chargeur
5 V). `usb_serial_jtag_is_connected()` doit alors renvoyer faux -- si un
chargeur le fait passer pour un ordinateur, le pot ne dormira jamais sur
batterie. A eprouver avec un chargeur, pas avec le PC.

## Optimisation du code (fait)

Trois chantiers, plus deux findings trouves en chemin.

- **`http_server.c` : 1113 -> 840 lignes** apres decoupage en quatre fichiers :
  `http_page.c` (page + script embarques), `http_etat.c` (table des pots,
  decision d'action, verrou, JSON du boitier), `http_server.c` (handlers + routes).
  `http_page_index` / `http_page_script` sont exportes ; `etat_pots`,
  `etat_nb_pots`, `etat_verrou`, `action_pour`, `recalculer_actions`,
  `boitier_json` sont declares dans `http_etat.h`.
  **L'etat reste public** (table + verrou) : une trentaine de sites le lisent
  champ par champ et aucun test ne couvre les handlers. Le passage a des
  accesseurs attend des tests ; c'est ecrit dans `http_etat.c` plutot que laisse
  au hasard.
- **`embed_taille()` sorti dans `components/arrosage_common/embed.c`** et couvert
  par 7 tests hote : c'est la fonction qui avait deja casse la page (octet NUL
  final d'EMBED_TXTFILES, script refuse, interface muette). Elle est desormais
  pure et testee. **72 tests hote, 0 echec** (65 avant).
- **Style verifie mecaniquement** : `.clang-format` (4 espaces, accolades
  attachees, pointeur a droite, 100 colonnes) + `tools/verifier_style.py`
  (`--dry-run --Werror`) branche dans le pre-vol de publication, et
  `tools/formater.sh` pour corriger. Test negatif fait : une violation fait
  echouer le controle, le formateur la repare.
- **Deux avertissements reels supprimes** (ils etaient noyes dans la sortie de
  build) : variable `ev` inutilisee dans `mqtt_noeud.c`, fonction morte
  `etat_connu_du_driver()` dans `wifi_sta.c`. **Les deux firmwares compilent
  maintenant sans un seul avertissement.**

Verifie apres decoupage, sur la carte : page 21 873 o, `/app.js` 28 843 o (==
disque), `/api/etat`, `/api/reglages`, `/api/espece?id=3`, journal, POST sans
code -> 401, `/api/admin` sans geste -> 403, interface rendue avec la mesure
vivante (94 %, brut 2363, « il y a 3 s »).

- **Installation automatisée depuis la 0.2.5** : bouton « Installer », l'image
  est écrite dans l'autre slot, le boîtier redémarre et confirme son image.
  Vérifié sur la carte (0.2.4 → 0.2.5 écrite sur `ota_1`, redémarrage, journal
  complet, arrosage rendu).
- **Piège à retenir** : `esp_http_client` a deux tampons de 512 octets par
  défaut — `buffer_size` (en-têtes reçus) et `buffer_size_tx` (ligne de
  requête). La redirection de GitHub vers `objects.githubusercontent.com`
  réécrit la ligne de requête avec une URL signée de plusieurs centaines de
  caractères : c'est `buffer_size_tx` qui déborde, et le message « Out of
  buffer » est identique pour les deux. Les deux sont dimensionnés (4096 et 2048).
- À savoir : après une publication, `api.github.com` peut servir la version
  précédente une minute (cache). Une vérification juste après une release peut
  donc annoncer l'ancienne ; la suivante est bonne.
- **Arrosage suspendu pendant une mise à jour** : verrou dans le maître, épreuve
  obligatoire décrite dans `docs/EPREUVE-MAJ.md`, contrôlée par
  `tools/verifier_regles.py` (un `decide_action` avec un booléen en dur fait
  échouer la publication).
