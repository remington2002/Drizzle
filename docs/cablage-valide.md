# Câblage réel validé — sonde Octopus EF04027 + AYWHP ESP32-C6

Validé le 13/12/2026 par mesure réelle sur la carte COM3.

## Brochage retenu

| Sonde | Fil | Broche carte |
|---|---|---|
| **G** | Noir | **GND** |
| **V** | Rouge | **3V3** |
| **S** | Jaune | **0** (GPIO0, ADC1_CH0) |

## Valeurs mesurées

| Condition | Valeur brute 12 bits |
|---|---|
| Pointes à l'air | ~2170–2200 |
| Pointes dans l'eau | ~2400 |
| Broche `0` reliée au 3V3 (contrôle) | 3291 |
| Broche `0` nue (flottante) | ~100–2300, instable |

**La sonde est résistive inversée** : la valeur **monte** quand le milieu conduit mieux.
Ne pas supposer « plus humide = valeur plus basse ».

## Pièges rencontrés sur cette carte

1. **La broche `4` n'est pas un canal ADC exploitable.** Un 3V3 injecté dessus donne 79 au lieu de 3300.
   Le diagnostic `idf.py monitor` sur canal 4 est du bruit.

2. **La broche `3` lit 0 en permanence**, même sans fil branché, avec pull-up interne activé.
   Inutilisable comme entrée.

3. **La broche `0` est la seule validée ADC** sur cette carte, après test à 3291 sur 3V3.

4. **Les broches TX/RX/0/1 sont proches du pont USB.** Vérifier qu'aucun fil ne touche les contacts voisins.

5. L'alimentation par **GPIO** (pilotage de la sonde) n'a pas été retenue ici : alim sur 3V3 en
   permanence pour les tests. À rétablir en Task 6 pour la consommation.

## Atténuation ADC

`ADC_ATTEN_DB_12` + `ADC_BITWIDTH_12` : plage 0–3,3 V, pleine échelle ~3300.
Saturation au‑delà de 3300 (une entrée à 3,3 V lit 3291, pas 4095).

## Échelle réelle de la sonde — CORRECTION IMPORTANTE

Source : fiche technique Elecfreaks EF04027.

| État du sol | Valeur de sortie |
|---|---|
| sec | **0–300** |
| humide | **300–700** |
| dans l'eau | **700–950** |

**Sortie annoncée : 0 à 4,2 V** — la sonde peut dépasser les 3,3 V de l'ESP32.
Alimentée en 3V3, sa sortie plafonne donc à 3,3 V (ADC ≈ 3300) et la partie
haute de l'échelle est tronquée.

### Pourquoi les mesures précédentes étaient fausses

Les valeurs 2170–3000 relevées plus tôt (**air ~2200, eau ~2400, terreau arrosé
~2765**) ne correspondent à **aucune** plage de la fiche technique. Cause réelle :
la sonde était alimentée en **3V3 en continu**, donc elle chauffait et sa
résistance dérivait vers le haut. Les mesures étaient saturées et instables
(écart-type 148, variations de 87 entre deux lectures à 2 s d'intervalle).

Une fois l'alimentation **pilotée par GPIO** (coupée entre deux lectures),
la sonde lit sa vraie valeur : **~145**, c'est-à-dire « sol sec » — cohérent
avec la fiche technique, et **stable à ±2**.

**Conséquences :**
- L'ancienne calibration `CAL_SEC 2080 / CAL_HUMIDE 2765` était sans objet :
  elle transformait un décalage thermique en pourcentage. Remplacée par
  l'échelle officielle `0 / 950`.
- Le fil rouge doit rester sur un **GPIO**, jamais sur 3V3, sinon la dérive
  revient.
- Ne pas activer `gpio_set_drive_capability` en espérant « plus de courant » :
  testé, ça ne change rien. Le défaut de 20 mA suffit à la sonde.

## Ce qui reste à faire

- **Calibration 2 points dans le substrat réel** : sonde dans de la terre sèche
  (relever), puis après arrosage (relever). C'est la seule mesure qui donne un
  pourcentage qui veut dire quelque chose. Tant qu'elle n'est pas faite, le %
  affiché n'indique qu'une tendance.
