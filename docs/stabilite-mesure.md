# Stabilité de la mesure — sonde Octopus EF04027

Mesuré le 13/12/2026 sur 20 minutes (602 mesures), terreau d'un pot réel,
alimentation 3V3 permanente, GPIO0 (ADC1_CH0).

## Résultats

| Série | min | max | amplitude | écart-type | moyenne |
|---|---|---|---|---|---|
| Mesure instantanée | 2195 | 3000 | **805** | **218** | 2699 |
| Moyenne glissante 30 s | 2330 | 2988 | **658** | **161** | 2696 |

**Le moyennage sur 30 s ne gagne que 20 % d'amplitude.** Ce n'est donc pas du bruit
haute fréquence : c'est une dérive lente, sur des dizaines de secondes, que moyenner
ne supprime pas.

Sur la capture, la valeur monte régulièrement de 2756 à 2988 en 20 minutes, sans
arrosage — le terreau continuait d'absorber l'eau ou la sonde dérivait.

## Autre mesure : alimentation pulsée vs continue

| Alimentation | Amplitude sur 10 min | Écart-type |
|---|---|---|
| 3V3 permanent | 880 | 263 |
| GPIO2 pulsé (200 ms/2 s) | **4** | **0,7** |

Le pulsé supprime totalement le bruit — mais **le GPIO2 ne fournit pas les 35 mA**
de la sonde, la valeur tombe à 148 au lieu de ~2700. La stabilité mesurée en pulsé
est donc celle d'un signal mort, pas d'une vraie mesure.

## Conséquence pour la conception

Une mesure instantanée seule donne **±200 points d'incertitude** sur un écart
sec/humide de 683 points. C'est insuffisant : le système arroserait au hasard.

**Contournement retenu :**

1. **Mesurer longtemps** : le nœud se réveille, alimente 10 s, prend ~300 échantillons,
   moyenne. Coût ~0,1 mAh/jour. C'est la seule façon d'avoir une mesure fiable.
2. **Médiane glissante côté maître** : garder les 10 dernières mesures et décider sur
   leur médiane. Gratuit, réaction en ~5 h à raison d'un cycle par 30 min.

**Si ça ne suffit pas** : passer à un capteur capacitif v1.2, réputé stable à ±20 points.
L'interface `arrosage_sensor` ne change pas.

## Alimentation : le point bloquant

L'EF04027 tire **35 mA**. Aucun GPIO du C6 ne les fournit durablement (limite pratique
~20 mA, avec chute de tension). Il faut un **MOSFET logic-level** (IRLZ44N ou équivalent)
pour couper l'alimentation :

```
3V3 ──► sonde (V)
sonde (G) ──► drain MOSFET
source MOSFET ──► GND
gate MOSFET ──► GPIO (via 10 kΩ vers GND)
```

Le même montage sert à la pompe (Task 5). Sans lui : pas d'économie d'énergie, pas
d'autonomie sur batterie, et la sonde chauffe.

## Fichiers de mesure

- `mesures/sechage-2026-12-13.csv` — 130 mesures, 3V3 permanent, terreau qui absorbe
- `mesures/pulse-2026-12-13.csv` — 299 mesures, GPIO2 pulsé (signal mort, 148)
- `mesures/final-2026-12-13.csv` — 602 mesures, 20 min, analyse ci-dessus
- `graphe-sechage.html` — visualisation (regénérer avec `generer_graphe.py`)
