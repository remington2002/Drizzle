# Schéma de configuration

Composant : `components/arrosage_config`. Version de schéma courante : **1**.

## Structure

```c
typedef struct {
    uint16_t seuil_arrosage;    /* % — arroser si humidité < seuil_arrosage */
    uint16_t seuil_arret;       /* % — arrêter dès que humidité >= seuil_arret */
    uint16_t intervalle_reveil_s;
    uint8_t  espece_id;
} pot_config_t;
```

## Règles de validation (`config_valider`)

| Règle | Raison |
|---|---|
| `seuil_arrosage < seuil_arret` | Sans hystérésis, la pompe oscillerait à chaque mesure |
| `0 <= seuils <= 100` | Ce sont des pourcentages |
| `300 <= intervalle_reveil_s <= 3600` | Sous 5 min la batterie fond ; au-delà d'1 h la plante peut sécher |
| `espece_id` libre (0–255) | 0 = espèce générique |

`ESP_ERR_INVALID_ARG` si une règle casse, `ESP_OK` sinon. `NULL` → `ESP_ERR_INVALID_ARG`.

## Format JSON (export/import)

```json
{"v":1,"seuil_arrosage":30,"seuil_arret":45,"intervalle_s":1800,"espece":0}
```

- `v` = version du schéma. **Import refuse `ESP_ERR_NOT_SUPPORTED` si `v != 1`.**
  On ne devine pas la sémantique d'une version future.
- Le buffer d'export doit faire au moins ~90 octets ; 256 est confortable.
  `ESP_ERR_INVALID_SIZE` si trop court.
- Import d'un JSON incomplet (champ manquant) → `ESP_ERR_INVALID_ARG`.
- Import d'un JSON qui viole les bornes → `ESP_ERR_INVALID_ARG`.

## Persistance NVS

Namespace `arrosage`, clé `pot`, stockage **blob binaire** (`sizeof(pot_config_t)`).

- `config_load_pot` retourne **une erreur** si rien n'est stocké, mais remplit
  quand même `out` avec le défaut. Le nœud doit pouvoir démarrer sur une NVS vierge.
- Une config stockée mais invalide (corruption, ancienne version) est remplacée par
  le défaut et `config_load_pot` retourne `ESP_ERR_INVALID_STATE`. **On ne refuse
  jamais le démarrage** pour une config pourrie : une plante qui sèche est pire que
  des seuils par défaut.

## Tests

`tests/host/` — 17 tests, exécutés avec MSVC (pas besoin de la carte) :

```bash
E:/Espressif/run_host_tests.bat
```

Le harnais fournit des stubs : `unity.h` (assertions), `cjson_stub.c`
(parse/print JSON plat), `nvs_stub.c` (NVS en mémoire).

**Ces stubs ne sont pas ESP-IDF** : ils servent à tester la logique pure. Le
composant est aussi compilé pour esp32c6 dans `node/build`, ce qui valide l'API
réelle (cJSON, nvs_flash).
