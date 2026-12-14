# Arrosage automatisé ESP32-C6 — Document de conception

**Date :** 2026-12-13
**Auteur :** Rémy + Hermes
**Statut :** conception validée côté produit, prête à planifier

---

## 1. Intention et pourquoi

Un système d'arrosage automatique pour plantes d'intérieur, **entièrement local**, sans cloud ni
Home Assistant obligatoire, conçu pour être un jour commercialisable sous forme de kit reproductible.

Objectifs :

- Un pot = un capteur d'humidité + une pompe. Plusieurs pots dans une maison.
- Un maître coordonne, stocke la configuration et sert une interface web.
- Le client ne fait qu'une chose : choisir l'espèce de la plante.
- Le système arrose seul, sans que le client clique jamais.

Le pourquoi des choix : voir §5 *Approches*.

---

## 2. Objectifs / Non-objectifs / Anti-objectifs

**Objectifs**

- Arrosage fiable, sans intervention humaine après le setup.
- Reproductible : même firmware pour tous les nœuds, identité dans le maître.
- Interface web servie par le maître, aucune application mobile.
- Fonctionnement dégradé si le maître ou le Wi-Fi tombe.
- Consommation contenue : nœuds en deep-sleep, défaut 30 min.
- Mises à jour OTA sûres (signées, avec rollback).

**Non-objectifs (v1)**

- Météo / prévisions.
- Arrosage extérieur, jardin, plusieurs zones irriguées.
- Application mobile, compte client, cloud.
- Mesure du niveau d'eau du réservoir (v2 — panne n°1 en usage réel, mais pas au premier jet).
- Certification CE : le v1 est pour usage personnel.

**Anti-objectifs** (échec même si ça « marche »)

- Un nœud qui dort avec la pompe ouverte.
- Un OTA qui brique un boîtier.
- Un seuil en % qui ne veut rien dire chez le client faute de calibration.
- Une config qui oblige à reflasher un pot enterré.

---

## 3. Contraintes

**Matériel**

- ESP32-C6FH4, QFN32, 4 MB de flash **dans le boîtier** (pas de flash externe).
- 22 GPIO utiles ; GPIO24–30 mangés par la flash.
- USB-Serial/JTAG natif (VID:PID `303A:1001`), GPIO12 = D−, GPIO13 = D+.
- Strapping : GPIO8, GPIO9 (GPIO9 = boot). Ne rien brancher sur GPIO9.

**Guidelines utilisateur (prioritaires)**

1. **Faire simple** — pas d'abstraction prématurée, pas de framework web.
2. **Voir à long terme** — config versionnée, export/import, OTA, protocole numéroté.
3. **Planète** — consommation minimale, fréquence de réveil par défaut 15–30 min.

**Budget**

- Premier pot visé : ~25 € de composants. Dev board, capteur DFRobot SEN0308 (IP65).
- Pas de concours de coût avant validation d'usage.

---

## 4. Architecture retenue

```
┌────────────── MAÎTRE (ESP32-C6) ──────────────┐
│  - broker MQTT embarqué  (espressif/mosquitto) │
│  - serveur HTTP : UI web (SPIFFS) + API REST   │
│  - DB espèces embarquée (www/especes.json)     │
│  - décision d'arrosage (seuils, calibration)   │
│  - vérifie GitHub 1×/h → cache local du .bin   │
│  - OTA : sert le firmware, décide du moment    │
└───────────────┬───────────────────────────────┘
                │ Wi-Fi maison, MQTT (LAN)
                │ retained pour les nœuds endormis
    ┌───────────┴────────────┬─────────────────────┐
┌───▼───────┐          ┌─────▼─────┐         ┌─────▼─────┐
│ NŒUD #1   │          │ NŒUD #2   │         │ NŒUD #3   │
│ C6+capteur│          │ ...       │         │ ...       │
│ +pompe    │          └───────────┘         └───────────┘
└───────────┘
  deep-sleep 30 min
  copies locales des seuils
```

### 4.1 Sens de communication

**Le nœud initie, le maître répond.** Un nœud en écoute permanente coûte 80–120 mA ;
un nœud qui pousse toutes les 30 min coûte ~2 mA moyen. Le maître reste la source de vérité.

### 4.2 Le nœud ne dort jamais pendant qu'une pompe tourne

Le deep-sleep d'ESP-IDF **conserve l'état des GPIO**. Pendant l'action :

- mesure en continu (1 Hz) ;
- arrêt sur **seuil atteint** OU **plafond dur de temps** (15 s, indépendant du maître) ;
- arrêt si **l'humidité ne bouge pas** alors que la pompe tourne (réservoir vide / sonde morte) ;
- puis 3 mesures espacées, rapport au maître, **ensuite** deep-sleep.

**La sécurité vit dans le nœud.**

### 4.3 Mode dégradé autonome

Le nœud garde une copie locale des seuils en NVS. Après 3 échecs consécutifs de contact
(~90 min), il entre en mode autonome et arrose sur ses seuils locaux. Retour au normal
dès que le maître répond.

**Pas d'OTA en mode autonome** : sans maître, pas de mise à jour.

### 4.4 MQTT sur le maître

Composant `espressif/mosquitto` : ~60 Ko de programme, ~2 Ko de heap au démarrage,
~4 Ko par client. Avec 8 pots : ~34 Ko de heap. Sur 512 Ko de SRAM, confortable.

Topics :

```
pot/<mac>/etat       nœud → maître    humidité, calibration, état pompe, version
pot/<mac>/consigne   maître → nœud    retained : action, cadence, seuils
pot/<mac>/maj        maître → nœud    retained : version dispo, sha256
pot/<mac>/lwt        nœud → maître    "online" / "offline"
maj/dispo            maître           retained : dernière release connue
```

**Publier en QoS 1 et attendre le PUBACK avant `esp_deep_sleep_start()`.** En QoS 0 le
paquet peut être encore dans le buffer quand la radio s'éteint.

### 4.5 Fréquence de réveil

Réglable **5–60 min**, défaut **30 min**. Mode auto : 30 min stable, 5 min quand
l'humidité approche du seuil, 1 min après un arrosage (le temps de 3 mesures).

Le maître donne la cadence dans sa réponse : `{"sleep": 1800}`. Aucun reflash.

---

## 5. Approches considérées

| # | Approche | Ce qu'elle coûte | Pourquoi écartée ou retenue |
|---|---|---|---|
| A | **Maître + nœuds MQTT, deep-sleep, UI web servie par le maître** | ~2 mA/nœud, code C ESP-IDF, 1 broker embarqué | **RETENUE** — local, standard, économe, sans cloud |
| B | ESPHome + Home Assistant | rien à coder, mais dépendance à HA, config dans le firmware ou dans HA | Rejetée : l'utilisateur veut un projet autonome sans HA |
| C | Chaque pot autonome, maître = simple visualisation | survit à tout, mais aucun contrôle central | Rejetée : perte de la centralisation de la configuration |
| D | ESP-NOW / Zigbee / Thread | pas de dépendance au routeur, meilleure portée | Rejetée : tous les pots sont **à l'intérieur**, le Wi-Fi de la maison couvre. Une seule antenne, une seule radio : complexité gratuite |
| E | Protocole HTTP maison sans MQTT | moins de dépendances | Rejetée : `retained` et `LWT` sont exactement le besoin (nœud endormi, supervision), les réécrire est du travail pour rien |

**Choix de stack : ESP-IDF en C.** Le serveur HTTP, mDNS, OTA, MQTT, TLS et le chiffrement
sont fournis par le framework. Reconstruire ça en Rust sur C6 coûterait le temps de débogage
que le projet n'a pas.

---

## 6. Provisioning

**Identité dans le maître, jamais dans la carte.**

1. Le nœud sort **muet d'usine** : même binaire que les autres, seule la MAC l'identifie.
2. Premier boot → AP de setup `Pot-XXXXXX` (WPA2, mot de passe sur l'étiquette).
3. Page captive : scan SSID (via `/scan.json`), champ mot de passe avec bouton « œil ».
4. Il rejoint le réseau, s'annonce en **UDP broadcast** (`{mac, nom, version}` port 8888).
5. Le maître le reçoit et l'affiche : « Nouveau pot détecté — [Appairer] ».
6. Le client clique → le maître dérive la clef `HMAC(secret_maître, mac)` et l'envoie.
7. Le nœud l'écrit en NVS. Le client choisit l'espèce → seuils appliqués.
8. **Calibration 2 points** (sonde à l'air, puis dans l'eau) → échelle 0–100 % de ce pot.

**Le maître est lui-même un SoftAP au premier boot** (même code) : c'est le seul moyen de
le trouver sans IP connue. Ensuite mDNS `arrosage-maitre.local`, IP affichée en secours.

**Ce qu'un téléphone ne peut pas faire** : transmettre son mot de passe Wi-Fi. Ni iOS ni
Android ne l'exposent à une page web. Le client le tape une fois. Point.

**Réinitialisation** : appui long 5 s sur BOOT → retour au mode setup, sans perdre les
données de calibration.

---

## 7. Sécurité

| Couche | Choix |
|---|---|
| Nœud ↔ maître | HMAC-SHA256 par message (méthode + topic + corps + timestamp) |
| Clef du nœud | dérivée par le maître : `HMAC(secret_maître, mac)`, jamais dans le binaire |
| Anti-replay | timestamp ±30 s + compteur par nœud |
| Auth broker | un utilisateur + mot de passe par nœud, ACL `pot/<mac>/#` |
| UI / API | Bearer token 32 octets, généré au premier boot, régénérable |
| OTA | **signature de l'image vérifiée** (ECDSA), refus de downgrade |
| TLS | pas sur le LAN ; à activer seulement si le maître est exposé hors du réseau |

---

## 8. Mise à jour OTA

**Le maître centralise, une seule requête pour tout le parc.**

```
toutes les heures :
  maître → api.github.com/repos/<repo>/releases/latest
  → si tag > version locale : télécharge le .bin une fois, vérifie la signature
  → publie maj/dispo (retained) {version, sha256}

à chaque réveil de nœud :
  lit maj/dispo
  si version == la sienne → rien
  si update_auto ON et maintenant ∈ créneau (jour coché + heure de début)
      → maître répond skip (pas d'arrosage ce cycle)
      → nœud termine un arrosage en cours (max 15 s)
      → nœud télécharge depuis le MAÎTRE, applique, reboot
      → rollback automatique si `esp_ota_mark_app_valid_cancel_rollback` n'est pas atteint
      → reboot, puis reprise de la boucle normale : le prochain réveil périodique (≤30 min)
        remonte une mesure fraîche et le maître redécide s'il faut arroser
  si update_auto OFF → vérifie quand même, notifie dans l'UI, bouton « Installer »
```

**Règles invariantes**

- Jamais d'OTA pendant qu'une pompe est ouverte.
- Signature obligatoire — **non déverrouillable par le client**.
- Le bouton manuel contourne jours et heure, **pas** la pompe ni la signature. Grisé si une pompe tourne.
- Pas d'OTA en mode autonome (maître absent).

**Configuration OTA (volontairement minimale)**

```json
{ "update_auto": true, "jours": [1,2,3,4,5], "heure_debut": "02:00" }
```

Vérification GitHub toutes les heures (fixe, non réglable).
Après l'OTA, **rien de spécial** : le nœud redémarre et reprend la boucle normale. Le prochain
réveil périodique (≤30 min) remonte une mesure fraîche ; si le pot a soif, le maître lui envoie
l'ordre d'arrosage comme n'importe quel autre cycle. Pas de reprise mécanique, pas de mesure
forcée au reboot — 30 min de retard sur un arrosage est sans conséquence.

**Table de partitions (4 MB)** — à graver dès le premier flash :

| Nom | Type | Offset | Taille |
|---|---|---|---|
| nvs | data | 0x009000 | 24 KB |
| otadata | data | 0x00F000 | 8 KB |
| phy_init | data | 0x011000 | 4 KB |
| ota_0 | app | 0x020000 | 1536 KB |
| ota_1 | app | 0x1A0000 | 1536 KB |
| www | spiffs | 0x320000 | 896 KB |

---

## 9. Matériel du nœud

| Fonction | GPIO | Remarque |
|---|---|---|
| Capteur analogique | GPIO0 (ADC1_CH0) | vidé de 32 lectures moyennées |
| Alim capteur (interruptible) | GPIO1 | **n'alimenter que pendant la mesure** (électrolyse) |
| Gate MOSFET pompe | GPIO6 | + 10 kΩ pulldown |
| Bouton setup | GPIO1 ou GPIO2 | **jamais GPIO9** (strapping boot) |
| USB D− / D+ | GPIO12 / GPIO13 | réservés |
| Flash | GPIO24–30 | interdits |

**Pompe** : charge inductive → **diode 1N5819 en roue libre** (cathode au +5 V, anode au
drain) obligatoire, ferrite sur le câble, découplage près du moteur. À prévoir dès la
première carte, pas après l'échec EMC.

**Capteur** : DFRobot SEN0308 (IP65). Sortie 0–3 V sur un ADC non linéaire → moyenne
de 32 lectures, **calibration 2 points obligatoire**.

---

## 10. Interface

Cible visuelle : `docs/mockup-maitre.html` (validée par Rémy).

- Grille de cartes, une par pot : nom + espèce, humidité en % avec **barre et deux repères
  de seuils**, état lisible sans lire de chiffres, actions de diagnostic.
- Bandeau de détection d'un nouveau pot avec bouton **[Appairer]**.
- Onglets : Mes pots, Espèces, Journal, Configuration.
- Réglages OTA : toggle auto, cases à cocher des jours, heure de début.
- Le client **ne clique jamais** pour arroser : l'UI est un tableau de bord et un outil de diagnostic.

---

## 11. Ce qui reste à la charge du builder

- Choix exact des noms de fichiers et des modules dans le dépôt.
- Découpage fin des tâches d'implémentation.
- Format précis des messages MQTT (champs JSON).
- Choix de la bibliothèque de signature OTA (mbedTLS ECDSA).

---

## 12. Vérifications qui font foi

Aucune affirmation sans exécution :

1. `esptool` répond `Detecting chip type` avant d'annoncer une carte détectée.
2. La conso réelle se mesure avec un instrument, pas depuis une fiche technique.
3. Un OTA se valide par un cycle complet : flash → update → rollback forcé → retour.
4. Un arrosage se valide en voyant l'eau, pas en lisant un log.
