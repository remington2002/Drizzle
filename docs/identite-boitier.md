# Identité des boîtiers : nom réseau et unicité

## Comment le nom est construit

```
Arrosoir-XXXXXX      (16 caractères, tient sur un écran de téléphone)
```

Les 6 caractères hexadécimaux viennent de **3 octets** du bloc `OPTIONAL_UNIQUE_ID`,
gravé en usine par Espressif dans chaque puce ESP32-C6.

**Ce n'est pas un numéro de série.** Espressif ne grave ni lot, ni wafer, ni
compteur : seulement 128 bits aléatoires uniques par puce, et la MAC.
Il n'existe donc aucun numéro lisible sur une étiquette pour l'instant.

## Risque de collision

L'espace est de 2²⁴ = **16 777 216** valeurs (3 octets).

| Nombre de pots | Risque que deux se ressemblent |
|---|---|
| 2 | 0,000006 % (1 sur 16,8 millions) |
| 10 | 0,00027 % |
| 100 | 0,030 % |
| 500 | 0,74 % |
| 1 000 | 2,9 % |
| 5 000 | ~52 % |

**En usage domestique, le risque est nul en pratique.** Deux pots identiques
sur deux continents ne se croisent jamais : le nom n'a d'importance que dans
un même voisinage Wi-Fi, soit ~10 réseaux visibles. À cette échelle : 1 chance
sur 370 000.

**Le vrai risque est commercial** : deux voisins qui achètent le même kit
verraient deux `Arrosoir-A1B2C3` dans leur liste, sans pouvoir distinguer
lequel est le leur sans débrancher l'autre.

## Solution pour la commercialisation

Graver un **numéro séquentiel en NVS à la fabrication** :

```
Arrosoir-0001 … Arrosoir-9999
```

Zéro collision garantie, nom court, lisible, et **imprimable sur l'étiquette**
à côté du code d'accès. C'est ce que fait tout produit vendu.

Étape de production nécessaire :
1. Flasher le firmware
2. Écrire le numéro de série en NVS (`nvs_tool.py`)
3. Imprimer l'étiquette (numéro + code d'accès)

Le firmware lit le numéro en NVS s'il existe, et retombe sur l'identifiant
eFuse sinon — donc le prototype actuel continue de fonctionner sans étape de
production.

## Décision

- **Prototype (maintenant)** : identifiant eFuse, 3 octets. Suffisant.
- **Produit vendu** : numéro séquentiel en NVS. À faire au moment du packaging,
  pas avant — ça n'apporte rien tant qu'il n'y a qu'un pot.

## Voir aussi

- `prov_nom_boitier()` dans `components/arrosage_prov/prov.c`
- `PROV_AP_PREFIXE` dans `components/arrosage_prov/include/prov.h`
- Code d'accès de la page de configuration : `prov.h`, section `PROV_CODE`
