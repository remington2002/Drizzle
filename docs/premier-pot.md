# Premier pot — liste de courses et câblage

Objectif : **1 nœud fonctionnel** branché sur le C6 déjà en main (MAC `AA:BB:CC:DD:EE:FF`, COM3),
pour valider la chaîne de bout en bout avant d'en faire 2 de plus.

---

## 1. Ce que tu as déjà

| Élément | État |
|---|---|
| ESP32-C6FH4 (Super Mini), flash 4 MB vierge | ✅ branché, vu en COM3 |
| esptool 5.7 opérationnel (`scratch/.espvenv`) | ✅ |
| Wi-Fi maison, Home Assistant | ✅ |
| Alim de quoi tester (USB du PC) | ✅ |

---

## 2. À commander — kit minimal pour 1 pot

Prix relevés AliExpress/TME, hors port et TVA. Quantités achetées en lot : le coût unitaire
chute dès qu'on ne prend pas à l'unité.

| # | Composant | Réf. | Qté | Prix lot | Utile pour |
|---|---|---|---|---|---|
| 1 | Capteur capacitif **IP65** | DFRobot **SEN0308** (Gravity V2.0) | 1 | **~11 €** | Mesure — choix produit, pas le v1.2 à 0,95 € |
|   | *alternative pas chère pour tester* | Capacitif V1.2 nu | 1 | ~0,95 € | Validation du principe seulement |
| 2 | Pompe submersible 3–6 V, 120 L/h | `DC 3-6V 120L/H` | 2 | **~2,40 €** (lot) | Arrosage (1 de rechange) |
| 3 | MOSFET canal-N logique TO-220 | **IRLZ44N** | 10 | **~2,50 €** | Commande pompe |
| 4 | Diode Schottky 1 A / 40 V | **1N5819** | 100 | **~1,10 €** | Roue libre pompe |
| 5 | Résistances 220 Ω et 10 kΩ 1/4 W | lot 100 | 100 | **~0,55 €** ×2 | Gate + pulldown |
| 6 | Tuyau silicone 4 mm ID | lot 1 m | 1 m | **~1,20 €** | Eau vers le pot |
| 7 | Boîtier ABS IP65 100×68×50 | HF-H-1 | 1 | **~2,50 €** | Protection |
| 8 | Alim USB 5 V 1 A, prise EU | chargeur mural | 1 | **~1,30 €** | Alimentation |
| 9 | Ferrite sur câble pompe (clamp) | lot | 1 | ~1,50 € | **EMC — à prévoir maintenant** |
| 10 | Plaque de test ou perçage (veroboard) | 5×7 cm | 1 | ~0,80 € | Prototype |
| | | | | **≈ 25 €** | |

Optionnel, pour plus tard (maître + UI) : rien à acheter, c'est le même C6.

---

## 3. Câblage — nœud

```
                        ┌──────────────────── ESP32-C6 ────────────────────┐
                        │                                                  │
   Alim 5V              │  VBUS/5V ──────────► pompe (+)                   │
   (USB-C) ─────────────┼─ GND ──────────────► GND commun                  │
                        │  3V3 ──────────────► capteur VCC                 │
                        │  GPIO0 (ADC1_CH0) ─► capteur AOUT       (brut)   │
                        │  GPIO1  ◄──────────  bouton BOOT/setup (10k↑)    │
                        │  GPIO9  ──────────►   (strapping, ne pas charger)│
                        │                                                  │
                        │  GPIO6 ──[220Ω]──► Gate IRLZ44N       (pompe)    │
                        │               └─[10kΩ]── GND (pulldown gate)     │
                        │                                                  │
                        │  Alim pompe :                                    │
                        │  +5V ──► Drain                                     │
                        │  GND ──► Source                                    │
                        │  Pompe entre +5V et Drain  ⚠ voir diode         │
                        └──────────────────────────────────────────────────┘
```

**Point critique — la diode de roue libre.** La pompe est une charge inductive.
Diode **1N5819 en inverse** entre le drain et +5 V :
cathode au **+5 V**, anode au **drain**. Sans elle, tu détruis le MOSFET au premier arrêt.

**Point critique — masse commune.** Alim USB et pompe doivent partager le GND, sinon
le MOSFET ne s'ouvre pas.

**Point critique — GPIO9.** C'est le strapping de boot. Ne rien y brancher qui tire vers 0 au démarrage.
Le bouton de setup va sur **GPIO1**, pas sur GPIO9.

---

## 4. Capteur — ce qu'il faut savoir avant de souder

- **Sortie analogique 0–3 V** (alimenté en 3,3 V). L'ADC du C6 : 12 bits, mais **non linéaire**
  et bruité. Une mesure = **moyenne de 32 lectures** avec un delay de 2 ms.
- **Ne jamais le laisser alimenté en permanence dans la terre** : électrolyse → corrosion.
  Alimenter le capteur **seulement pendant la mesure** (un GPIO qui sert de VCC, ou un MOSFET P).
  C'est ce qui fait vivre le capteur des années au lieu de 6 mois.
- **Calibration obligatoire, 2 points** :
  1. sonde dans l'**air** → valeur haute (ex. 2900/4095 en sec)
  2. sonde dans un **verre d'eau** → valeur basse (ex. 1200)
  3. l'humidité en % = `100 * (haut - raw) / (haut - bas)`, bornée 0–100

---

## 5. Ordre de travail

1. **Flasher un test ADC** : lire le capteur, l'afficher en brut sur le port série. 10 lignes de C.
2. **Flasher un test pompe** : ouvrir 2 s, fermer. Vérifier la diode AVANT d'alimenter la pompe.
3. **Calibrer** : air + eau, noter les deux valeurs.
4. **Brancher le Wi-Fi** + publier la mesure en MQTT sur un broker (public de test ou HA).
5. **Deep-sleep 5 min**, mesurer la consommation réelle avec un multimètre ou un INA219.
6. **Puis seulement** parler d'espèce, de seuils et d'interface.

---

## 6. À ne pas faire au premier jet

- Pas de détection de niveau d'eau dans le réservoir (capteur flotteur) → c'est la panne n°1 en usage réel,
  mais on l'ajoute après avoir vu le comportement sans.
- Pas de pompe en 12 V / secteur : reste en 5 V USB, plus sûr pour apprendre.
- Pas de PCB avant d'avoir un montage filaire qui marche 2 semaines.
- Pas de certification, pas de boîtier étanche **scellé** : tu vas l'ouvrir dix fois.
