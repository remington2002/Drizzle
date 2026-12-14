# Brancher la sonde Octopus EF04027 sur l'ESP32-C6

Sonde : **Elecfreaks Octopus Soil Moisture Sensor Brick, EF04027** — résistive.
Spec fiche constructeur : 3,3 V ou 5 V ; sortie **0–4,2 V** ; **35 mA**.

## Ce qu'il faut retenir avant de brancher

**Alimente-la en 3,3 V, jamais en 5 V.** La sortie monte à 4,2 V en 5 V : c'est au-dessus
de ce que l'ADC du ESP32-C6 tolère (~3,1 V utile, 3,3 V max absolu). En 3,3 V la sortie
plafonne vers 2,8 V — sûr.

**Ne l'alimente pas en continu.** 35 mA permanents = batterie morte en quelques jours, et
la sonde s'électrolyse. On l'alimente par un GPIO qui ne s'allume que pendant la mesure.

## Broches de la sonde

| Fil / repère | Rôle | Va vers |
|---|---|---|
| **V** (rouge) | alimentation | **GPIO2** du C6 (pas le 3V3 !) |
| **G** (noir) | masse | **GND** du C6 |
| **S** (jaune) | sortie analogique | **GPIO0** du C6 |

Le connecteur Elecfreaks est un JST‑PH2.0 à 3 broches avec détrompeur. Si tu n'as pas de
rallonge JST, coupe le connecteur ou utilise des câbles Dupont mâle enfichés dans le
connecteur femelle — le détrompeur impose le bon sens.

## Sur le module ESP32-C6 « Super Mini »

Repère les broches par leur **sérigraphie**, pas par leur position — les cartes varient.
Ce dont tu as besoin :

```
       ┌───────────────────┐
       │   ESP32-C6        │
       │   Super Mini      │
  GND ─┤ GND          3V3 ├── NE RIEN BRANCHER ICI (V de la sonde va sur GPIO2)
 GPIO2 ┤ 2             5V ├── (USB-C, alimente la carte)
 GPIO0 ┤ 0          GPIO4 ├──
       └───────────────────┘
```

**Trois fils, trois broches :**

1. **Fil rouge (V) → GPIO2**
2. **Fil noir (G) → GND**
3. **Fil jaune (S) → GPIO0**

Rien d'autre. Pas de résistance, pas de diode, pas de condensateur.

## Pourquoi GPIO0 et GPIO2

| Broche | Raison |
|---|---|
| **GPIO0** | ADC1_CH0 — canal ADC le plus courant, utilisable en deep-sleep (LP_ADC possible plus tard) |
| **GPIO2** | GPIO banal, pas de fonction de strapping au boot (GPIO8/GPIO9 en sont). Sortie 3,3 V, ~12 mA max par broche |

**Attention au courant de sortie d'un GPIO.** Un GPIO du C6 donne ~40 mA en pointe mais
c'est déconseillé au-delà de ~12 mA en continu. La sonde tire **35 mA** — au-delà de la
limite sur la durée d'une mesure courte (200 ms), c'est un peu chaud mais dans le pic
admissible. Si tu veux être propre, mets un petit transistor : on le fera si la mesure
est instable.

Si tu préfères ne pas tenter le sort, branche **V directement sur 3V3** pour l'instant :
la mesure marchera, seule la consommation sera mauvaise. On passe par GPIO2 quand on
mesurera la conso réelle (Task 6).

## Procédure de test

1. **Carte débranchée de l'USB.** Branche les trois fils. Vérifie avec les yeux, deux fois.
2. **Sonde dans l'air**, surtout pas dans l'eau pour le premier essai.
3. Rebranche l'USB.
4. Le firmware de test affiche la valeur brute une fois par seconde.

Valeurs attendues (indicatives) :

| Condition | Valeur brute |
|---|---|
| Dans l'air | **haute**, ~2500–4000 |
| Plongée dans un verre d'eau (partie métallique seulement) | **basse**, ~500–1200 |
| Sonde débranchée | 0 ou 4095 fixe — le firmware le traite comme une **erreur**, pas comme une mesure |

Si l'air et l'eau donnent des valeurs proches, c'est que la sonde n'est pas correctement
enfoncée, ou que le fil S est sur la mauvaise broche.

## Ne fais pas ça

- **Ne mets pas la sonde en 5 V.** 4,2 V en sortie sur l'ADC du C6.
- **Ne laisse pas la partie avec les pistes cuivre dans l'eau à ras du circuit.** Seule la
  partie « aiguilles » doit être immergée ; le circuit imprimé n'est pas protégé.
- **Ne la laisse pas alimentée dans la terre pendant des jours** — elle s'oxyde.
- **N'alimente pas le C6 par 5 V et la sonde par le 3V3 en même temps que tu manipules les
  fils.** Débranche l'USB avant de changer le câblage.
