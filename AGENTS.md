# arrosage

Kit d'arrosage automatique ESP32-C6 : maître MQTT + UI web, nœuds deep-sleep avec capteur
d'humidité et pompe.

## Objectif

Un système d'arrosage automatique pour plantes d'intérieur, **entièrement local, sans cloud
et sans Home Assistant**. Un maître coordonne plusieurs pots, stocke la configuration et sert
une interface web ; chaque pot est un nœud ESP32-C6 avec un capteur d'humidité capacitif et
une petite pompe.

Le client ne fait qu'une chose : choisir l'espèce de la plante. Ensuite le système arrose seul.

**Critère de succès (v1)** : 3 pots réels vivent 3 mois sans intervention humaine, sans
qu'aucune plante ne sèche ni ne soit noyée, avec le maître qui redémarre proprement et
les nœuds qui se mettent à jour tout seuls.

**Non-objectifs v1** : météo, extérieur, application mobile, cloud, certification CE
(le v1 est pour usage personnel — la vente est un projet ultérieur).

## Stack / structure

- **ESP-IDF v5.x en C** — un seul dépôt, deux firmwares : `master/` et `node/`,
  composants partagés dans `components/` (protocole, HMAC, config, provisioning, OTA).
- **MQTT** avec broker embarqué sur le maître (`espressif/mosquitto`).
- **UI web** : HTML/CSS/JS vanilla servi depuis SPIFFS, aucun framework, aucun build npm.
- **4 MB de flash** : deux slots OTA de 1,5 MB + 896 KB de fichiers web.
- Matériel : ESP32-C6FH4 (QFN32, flash 4 MB dans le boîtier), capteur DFRobot SEN0308
  (IP65), pompe submersible 3–6 V pilotée par MOSFET IRLZ44N.

```
master/        firmware du maître : broker, HTTP, UI, décision, OTA
node/          firmware du nœud : capteur, pompe, deep-sleep
components/    partagé : protocole MQTT, HMAC, NVS config, provisioning SoftAP
www/           UI web (embarquée dans master/)
docs/          conception, mockup, guide de montage
```

## Documents

- `docs/2026-12-13-arrosage-c6-design.md` — **document de conception, source de vérité**
  pour toute décision technique.
- `docs/mockup-maitre.html` — cible visuelle de l'UI (validée).
- `docs/premier-pot.md` — liste de courses et câblage du prototype.

## Règles de travail

- Réponds en français, ton direct et concret.
- Vérifie par exécution réelle (build, test, affichage), jamais par supposition.
- Ne jamais affirmer une date/un prix/une version sans source vérifiée.
- **Guidelines projet** : faire simple, voir à long terme, consommation minimale.

## Ce qui ne doit JAMAIS entrer dans le dépôt

Le dépôt est public : tout ce qui y est poussé est lisible par n'importe qui,
pour toujours. Avant chaque commit, ces cinq familles sont interdites :

1. **Adresses de mon réseau** — `192.168.x.x` de la maison, IP publique, nom de
   la box, SSID réel. Un exemple passe, l'adresse réelle non : le maître
   affiche la sienne sur son port série, le nœud la reçoit à l'appairage.
2. **Identifiants matériels** — MAC réelle, numéro de série, identifiant d'un
   pont Hue ou d'une caméra. Une MAC identifie un appareil précis.
3. **Secrets** — mot de passe Wi-Fi, mot de passe MQTT, clés OTA, jetons.
   Tout est généré au premier démarrage et stocké en NVS ; si un secret doit
   être compilé, c'est le signe d'une mauvaise conception.
4. **Chemins personnels** — arborescence de mon disque, nom d'utilisateur.
5. **Captures d'écran** non relues : elles montrent souvent une IP, un SSID ou
   un nom de machine dans un coin.

La vérification tient en une commande, à lancer avant de pousser :

```sh
# adresses privees, MAC, chemins de disque personnels, code d'acces historique
git ls-files -z | xargs -0 grep -nE "192\.168\.[0-9]+|([0-9a-f]{2}:){5}|[A-Z]:[\/](Users|projects|Espressif)|124816"

# et l'historique, pas seulement l'arbre : un secret retire reste lisible
git log --all -p | grep -nE "124816|dr1zzle|C95E82|14:[cC]1:[9][fF]"
```

Les valeurs d'exemple assumées sont `192.168.1.100` (maître), `192.168.4.1`
(passerelle du point d'accès, imposée par l'ESP) et `AA:BB:CC:DD:EE:FF`.

## Non négociable

- Le nœud ne dort **jamais** pendant qu'une pompe tourne.
- **Lire est ouvert, écrire ne l'est pas.** Toute route HTTP qui change quelque
  chose (espèce, réglages, installation, appairage) exige le code
  d'administration dans l'en-tête `X-Drizzle-Cle`. Le code n'est révélé qu'après
  un appui long sur le bouton du maître : le geste physique prouve la présence,
  le réseau non.
- **Tous les arrosages s'arrêtent au déclenchement d'une mise à jour**, et
  chaque version est éprouvée comme ça (`docs/EPREUVE-MAJ.md`). Une pompe qui
  tourne pendant un flash noie la plante sans que personne ne le voie.
- Pas d'OTA pendant un arrosage en cours ; signature d'image obligatoire.
- Un seuil en % sans calibration 2 points ne veut rien dire.
- L'identité vit dans le maître, jamais dans la carte.

## État courant

`ETAT.md` fait foi pour l'avancement (une page, mise à jour à chaque étape).

- Maître : portail Wi-Fi, broker, interface (Mes pots / Journal / Réglages),
  appairage, découverte réseau, journal persistant — vérifiés sur la carte.
- Pot : mesure, publication MQTT, appairage, LED, redécouverte du maître après
  redémarrage de celui-ci — vérifiés sur la carte.
- Reste : pompe (MOSFET en commande), calibration 2 points dans la terre.

Sonde : celle en main (Elecfreaks EF04027) est **résistive** — elle s'oxyde et
sa mesure dérive. Remplacer par une capacitive (DFRobot SEN0193, ou SEN0308
IP65 pour la version définitive) : le firmware gère déjà une caractéristique
inversée et une calibration 2 points, seuls les points de mesure changent.

## Matériel réel

- Carte : **AYWHP ESP32-C6 Super Mini** (Amazon), COM3. La MAC de la carte de
développement n'est pas publiée : `AA:BB:CC:DD:EE:FF` est un exemple.
  Broche `0` = seul ADC validé. Broche `3` collée à la masse. Broche `4` non-ADC.
- Sonde : **Elecfreaks Octopus EF04027**, résistive, 3 V ou 5 V, 35 mA,
  sortie **inversée** (valeur qui MONTE quand le sol conduit mieux).
