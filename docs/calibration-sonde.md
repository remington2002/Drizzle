# Calibration de la sonde — terreau réel

Mesuré le 13/12/2026 sur un pot de fleur réel, sonde Octopus EF04027 sur GPIO0 (ADC1_CH0),
atténuation 12 dB, 12 bits, 32 échantillons avec écartement min/max.

## Valeurs mesurées

| Milieu / état | Valeur brute | Stabilité |
|---|---|---|
| Pointes à l'air libre | ~2200 | ±15 |
| Pointes dans l'eau du robinet | ~2400 | ±30 |
| **Terreau sec** (état du pot avant arrosage) | **~2080–2150** | ±40 |
| **Terreau juste arrosé** (2 min après) | **~2765** | ±20 |
| Contrôle : broche reliée au 3V3 | 3291 | ±1 |
| Contrôle : broche nue (flottante) | 100–2400 | instable |

## Enseignements

1. **Écart sec/arrosé : ~683 points.** Largement suffisant pour poser des seuils avec
   hystérésis.
2. **Sens confirmé : la valeur MONTE quand le sol s'humidifie.** C'est l'inverse d'un
   capteur capacitif classique. Ne pas inverser la logique dans le code.
3. **L'eau n'est pas un bon étalon** : elle donne 2400, moins que le terreau arrosé.
   Le terreau (sels minéraux, matière organique) conduit mieux.
4. **Pas de saturation** : 2765 sur une échelle pleine à 3300 environ. Il reste de la marge
   pour un terreau très humide.
5. La lecture est **stable** (±20 à ±40), pas besoin de filtrage lourd au-delà du
   moyennage 32 échantillons déjà en place.

## Seuils provisoires

À poser dans la config du pot :

```
seuil_arrosage = 2250   (on arrose en dessous)
seuil_arret    = 2600   (on s'arrête au-dessus)
hysteresis     = 350 points (au lieu des 10 % prévus, car l'échelle utile est ~700)
```

**À réaffiner** après 2–3 cycles réels de séchage : on ne connaît pas encore la vitesse
de descente en terreau ni le point de flétrissement.

## Reste à mesurer

- Vitesse de séchage réelle (1 à 3 jours), pour savoir si l'intervalle de réveil de 30 min
  est adapté.
- Valeur en terreau **très sec** (après plusieurs jours sans eau) — le plancher réel.
- Valeur après arrosage **abondant** (risque de saturation) — le plafond réel.
- Comportement de la sonde dans le temps : une sonde résistive **s'oxyde**, la valeur de
  référence va dériver. Il faudra recalibrer périodiquement ou passer au capacitif.

## Pourquoi chaque sonde doit être calibrée séparément

Les valeurs ci-dessus valent **pour cet exemplaire précis**, pas pour toutes les EF04027.

| Source de dispersion | Ordre de grandeur |
|---|---|
| Tolérance des résistances internes (5–10 %) | plusieurs centaines de points |
| Dispersion du référentiel/offset de l'ADC entre cartes | quelques dizaines de points |
| Oxydation des pointes selon sol, pH, engrais | jusqu'à ~200 points après 6 mois |

**Conséquence de conception** : les seuils d'espèce sont exprimés en **pourcentage**, et le
nœud applique *sa* droite de calibration 2 points (stockée en NVS) pour convertir
pourcentage ↔ valeur brute. Une table de seuils en valeur brute commune à tous les pots
serait fausse pour la moitié des installations.

**Critère de validité d'une sonde** : l'écart sec / détrempé doit dépasser ~300 points.
En dessous, la sonde est inutilisable quelle que soit la calibration.

### Point ouvert

Calibrer « à l'air libre » ne donne pas la valeur d'un terreau sec — l'air est plus isolant.
Deux options à arbitrer au provisioning :
- calibration dans deux échantillons de terreau (sec / détrempé) — plus juste, plus lourd ;
- calibration air / eau avec un facteur de correction par espèce — plus simple, moins précis.
