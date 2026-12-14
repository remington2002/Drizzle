# Drizzle

Kit d'arrosage automatique ESP32-C6 : un **maître** qui coordonne les pots, un **nœud** par pot.

Tout est local. Pas de cloud, pas de Home Assistant, pas d'application mobile :
l'interface est une page web servie par le maître.

## Le principe

Le client ne fait **qu'une chose** : choisir l'espèce de la plante. L'espèce
définit les seuils d'humidité, et le système arrose seul ensuite.

Le maître est la source de vérité : il reçoit les mesures, décide quand
arroser, sert l'interface et centralise les mises à jour.

## Architecture

```
        ┌──────────────┐        MQTT        ┌──────────────┐
        │    Maître    │◄──────1883────────►│  Pot (nœud)  │
        │    ESP32-C6  │                    │   ESP32-C6   │
        ├──────────────┤                    ├──────────────┤
        │ broker MQTT  │                    │ capteur      │
        │ serveur HTTP │                    │ pompe        │
        │ UI web       │                    │ deep-sleep   │
        │ décision     │                    └──────────────┘
        │ OTA          │                           ▲
        └──────┬───────┘                           │
               │                              (1 par pot)
          navigateur
```

## Structure du dépôt

| Dossier | Rôle |
|---|---|
| `master/` | firmware du maître : broker, HTTP, UI, détection de mise à jour |
| `node/` | firmware du nœud : capteur, pompe, deep-sleep |
| `components/` | composants partagés (config NVS, provisioning, MQTT, capteur) |
| `tests/host/` | tests unitaires exécutés sur PC, sans matériel |
| `docs/` | conception, câblage, mesures |

Les composants sont réutilisables : `arrosage_prov` et `arrosage_wifi` servent
les deux firmwares à l'identique.

## Matériel

- **ESP32-C6FH4**, 4 MB de flash : deux slots OTA de 1,5 MB.
- Capteur d'humidité capacitif (sortie analogique), pompe 3–6 V pilotée par
  MOSFET IRLZ44N.
- Une sonde résistive tire 35 mA et chauffe si elle reste alimentée : elle ne
  doit être alimentée que pendant la lecture.

## Provisioning

Aucun secret n'est compilé dans le binaire. Au premier démarrage, le boîtier
ouvre un point d'accès Wi-Fi et sert une page de configuration depuis son
téléphone : on choisit le réseau et le mot de passe, le boîtier redémarre.

Un DNS de portail captif fait s'ouvrir la page automatiquement.

## Compilation

```bash
# maître
idf.py -C master build

# nœud
idf.py -C node build
```

Tests unitaires sur PC (aucun matériel requis) :

```bash
run_host_tests.bat
```

## État

Prototype fonctionnel : le nœud mesure et publie, le maître reçoit et affiche
en temps réel. Restent la calibration terrain, la commande de pompe, la
décision d'arrosage et l'application des mises à jour.

Voir `docs/2026-12-13-arrosage-c6-design.md` pour les décisions techniques.

## Non négociable

- Le nœud ne dort **jamais** pendant qu'une pompe tourne.
- Pas de mise à jour pendant un arrosage.
- Un seuil en pourcentage sans calibration à deux points ne veut rien dire.
- Les clés de signature ne sont **jamais** dans le dépôt.
