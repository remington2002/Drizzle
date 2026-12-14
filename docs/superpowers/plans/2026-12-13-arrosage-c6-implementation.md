# Arrosage ESP32-C6 — Plan d'implémentation

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Construire un kit d'arrosage local (maître MQTT + UI web, nœuds deep-sleep) qui arrose 3 pots sans intervention.

**Architecture:** Un dépôt ESP-IDF, deux apps (`master/`, `node/`) et des composants partagés (`components/`). Le nœud se réveille, mesure, publie en MQTT QoS 1, lit sa consigne retained, applique, se rendort. Le maître héberge le broker, l'UI web, la décision et l'OTA.

**Tech Stack:** ESP-IDF v5.x (C), `espressif/mosquitto`, `esp_http_server`, `nvs_flash`, `mbedtls`, `esp_https_ota`, SPIFFS, HTML/CSS/JS vanilla.

**Spec:** `docs/2026-12-13-arrosage-c6-design.md`

## Global Constraints

- Cible : **ESP32-C6FH4**, flash **4 MB**, `idf.py set-target esp32c6`.
- Table de partitions imposée (offset exacts, voir Task 1).
- **Défaut réveil : 1800 s**, plage 300–3600 s.
- **Plafond dur d'arrosage : 15 s**, non négociable, indépendant du maître.
- MQTT publié en **QoS 1**, PUBACK attendu avant `esp_deep_sleep_start()`.
- **HMAC-SHA256** par message, timestamp ±30 s, compteur anti-replay par nœud.
- Signature OTA d'image **obligatoire**, non déverrouillable.
- Aucune dépendance cloud obligatoire. Aucun framework web. Aucune appli mobile.
- Réponses et commentaires de code en français ; identifiants en anglais.
- Toute tâche se termine par `idf.py build` ou `pytest` vert + commit.

## Review Focus

Ce qui n'est couvert par aucun test de tâche mais qui cassera à l'usage :

1. **ADC saturé ou flottant** (sonde débranchée) : une valeur 0 ou 4095 lue comme « terre sèche » déclencherait un arrosage infini. Doit être traitée comme une **erreur de capteur**, pas comme une mesure.
2. **Le nœud rebranché sur secteur pendant un arrosage** : coupure de courant avec la pompe ouverte → au redémarrage la pompe doit être **fermée d'office** avant toute autre chose.
3. **Un nœud dont l'horloge n'a jamais été synchronisée** : le timestamp HMAC serait faux et toutes les requêtes rejetées. La sync SNTP doit précéder la première publication.
4. **Le maître redémarre pendant qu'un nœud applique un OTA** : le nœud télécharge depuis une IP qui disparaît au milieu du transfert. Il doit abandonner proprement (pas de slot à moitié écrit).
5. **Deux nœuds avec le même nom d'hôte mDNS** : deux cartes flashées avec le même binaire. Le nom doit contenir la MAC.

---

## Task 1: Squelette du dépôt, table de partitions, build des deux apps

**Files:**
- Create: `CMakeLists.txt` (racine, projet ESP-IDF multi-app via `EXTRA_COMPONENT_DIRS`)
- Create: `partitions.csv`
- Create: `sdkconfig.defaults`
- Create: `master/CMakeLists.txt`, `master/main/main.c`
- Create: `node/CMakeLists.txt`, `node/main/main.c`
- Create: `components/arrosage_common/CMakeLists.txt`, `include/version.h`, `version.c`
- Create: `docs/build.md`

**Interfaces:**
- Consumes: rien.
- Produces: `ARROSAGE_VERSION` (string `"0.1.0"`), `arrosage_version_string() -> const char*`.

- [ ] **Step 1: Écrire `partitions.csv` avec les offsets de la spec**

```
# Nom,    Type, Sous-type, Offset,   Taille
nvs,      data, nvs,       0x9000,   0x6000
otadata,  data, ota,       0xF000,   0x2000
phy_init, data, phy,       0x11000,  0x1000
ota_0,    app,  ota_0,     0x20000,  0x180000
ota_1,    app,  ota_1,     0x1A0000, 0x180000
www,      data, spiffs,    0x320000, 0xE0000
```

- [ ] **Step 2: Écrire le squelette des deux apps et du composant commun**

`components/arrosage_common/include/version.h` déclare
`#define ARROSAGE_VERSION "0.1.0"` et `const char *arrosage_version_string(void);`.
`version.c` retourne `ARROSAGE_VERSION`. Chaque `main.c` logge
`ESP_LOGI("app", "arrosage %s", arrosage_version_string());` et rien d'autre.

- [ ] **Step 3: Vérifier que les deux apps compilent**

Run:
```bash
cd master && idf.py set-target esp32c6 && idf.py build
cd ../node && idf.py set-target esp32c6 && idf.py build
```
Expected: `Project build complete` pour les deux, sans warning.

- [ ] **Step 4: Vérifier que la table de partitions est bien prise**

Run: `cd master && idf.py partition-table`
Expected: la sortie contient `ota_0` à `0x20000` et `ota_1` à `0x1a0000`.

- [ ] **Step 5: Flasher et vérifier sur la carte**

Run: `cd node && idf.py -p COM3 flash monitor`
Expected: au moniteur, `arrosage 0.1.0` apparaît après le boot.

- [ ] **Step 6: Commit**

```bash
git add CMakeLists.txt partitions.csv sdkconfig.defaults master node components docs/build.md
git commit -m "feat: squelette ESP-IDF, table de partitions OTA, deux apps"
```

---

## Task 2: Composant `arrosage_config` — schéma versionné, NVS, export/import

**Files:**
- Create: `components/arrosage_config/CMakeLists.txt`
- Create: `components/arrosage_config/include/config.h`
- Create: `components/arrosage_config/config.c`
- Create: `components/arrosage_config/test/CMakeLists.txt`, `test_main.c` (tests host, Unity)
- Create: `docs/config-schema.md`

**Interfaces:**
- Consumes: rien.
- Produces:
  - `typedef struct { uint16_t seuil_arrosage; uint16_t seuil_arret; uint16_t intervalle_reveil_s; uint8_t espece_id; } pot_config_t;` (pourcentages 0–100)
  - `esp_err_t config_load_pot(pot_config_t *out);`
  - `esp_err_t config_save_pot(const pot_config_t *in);`
  - `esp_err_t config_export_json(char *buf, size_t len);`
  - `esp_err_t config_import_json(const char *json, size_t len);`
  - `#define CONFIG_SCHEMA_VERSION 1`

- [ ] **Step 1: Écrire le test qui échoue — validation des bornes**

```c
void test_config_rejette_seuils_incoherents(void)
{
    pot_config_t c = { .seuil_arrosage = 50, .seuil_arret = 40,
                       .intervalle_reveil_s = 1800, .espece_id = 1 };
    TEST_ASSERT_EQUAL(ESP_ERR_INVALID_ARG, config_valider(&c));
}
```

Ajouter aussi : `test_config_rejette_intervalle_hors_bornes` (299 et 3601 refusés, 300 et 3600 acceptés) et
`test_config_accepte_seuils_coherents`.

- [ ] **Step 2: Lancer les tests, vérifier qu'ils échouent**

Run: `cd components/arrosage_config/test && idf.py --preview set-target linux && idf.py build`
Expected: FAIL — `config_valider` non défini.

- [ ] **Step 3: Implémenter `config_valider`**

Règles : `seuil_arrosage < seuil_arret`, les deux dans 0–100, `intervalle_reveil_s` dans 300–3600.
Retour `ESP_ERR_INVALID_ARG` sinon, `ESP_OK` sinon.

- [ ] **Step 4: Lancer les tests, vérifier qu'ils passent**

Run: idem Step 2. Expected: PASS sur les trois.

- [ ] **Step 5: Écrire et faire passer le test du JSON versionné**

```c
void test_export_contient_version_de_schema(void)
{
    char buf[256];
    TEST_ASSERT_EQUAL(ESP_OK, config_export_json(buf, sizeof buf));
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"v\":1"));
}
```

Puis implémenter `config_export_json` / `config_import_json` avec cJSON, et un test
`test_import_rejette_version_inconnue` (schema `v:99` → `ESP_ERR_NOT_SUPPORTED`).

- [ ] **Step 6: Commit**

```bash
git add components/arrosage_config docs/config-schema.md
git commit -m "feat(config): schéma versionné, validation des bornes, export/import JSON"
```

---

## Task 3: Composant `arrosage_auth` — signature HMAC et anti-replay

**Files:**
- Create: `components/arrosage_auth/CMakeLists.txt`
- Create: `components/arrosage_auth/include/auth.h`
- Create: `components/arrosage_auth/auth.c`
- Create: `components/arrosage_auth/test/CMakeLists.txt`, `test_main.c`

**Interfaces:**
- Consumes: rien.
- Produces:
  - `void auth_derive_key(const uint8_t *master_secret, size_t secret_len, const uint8_t mac[6], uint8_t out_key[32]);`
  - `esp_err_t auth_sign(const uint8_t key[32], const char *payload, uint32_t timestamp, uint32_t counter, char out_hex[65]);`
  - `esp_err_t auth_verify(const uint8_t key[32], const char *payload, uint32_t timestamp, uint32_t counter, const char *hex, uint32_t last_counter);`
  - `#define AUTH_TIMESTAMP_TOLERANCE_S 30`

- [ ] **Step 1: Écrire les six tests qui échouent**

```c
void test_sign_verif_ok(void);              /* même entrée => ESP_OK */
void test_verif_rejette_payload_altere(void);   /* ESP_ERR_INVALID_CRC */
void test_verif_rejette_timestamp_expire(void); /* ±31 s => ESP_ERR_INVALID_STATE */
void test_verif_rejette_compteur_rejoue(void);  /* counter <= last => ESP_ERR_INVALID_STATE */
void test_cle_derivee_depend_de_la_mac(void);   /* deux MAC => clés différentes */
void test_cle_derivee_est_stable(void);         /* deux appels => même clé */
```

- [ ] **Step 2: Lancer, vérifier l'échec**

Run: `cd components/arrosage_auth/test && idf.py --preview set-target linux && idf.py build`
Expected: FAIL — symboles non définis.

- [ ] **Step 3: Implémenter avec mbedtls**

`auth_derive_key` = `mbedtls_md_hmac(HMAC_SHA256, master_secret, mac, 6)`.
`auth_sign` signe `payload || "|" || timestamp || "|" || counter`, sortie hex minuscule 64 car.
`auth_verify` recalcule, compare avec `mbedtls_ct_memcmp`, puis vérifie fenêtre de temps et compteur.

- [ ] **Step 4: Lancer, vérifier les 6 tests verts**

Run: idem Step 2. Expected: `6 Tests 0 Failures`.

- [ ] **Step 5: Commit**

```bash
git add components/arrosage_auth
git commit -m "feat(auth): HMAC-SHA256 dérivé de la MAC, anti-replay temps+compteur"
```

---

## Task 4: Nœud — lecture du capteur, alimentation interruptible, calibration

**Files:**
- Create: `node/main/adc_sensor.h`, `node/main/adc_sensor.c`
- Create: `node/main/calibration.h`, `node/main/calibration.c`
- Create: `node/main/main.c` (modify)

**Interfaces:**
- Consumes: `pot_config_t` (Task 2).
- Produces:
  - `esp_err_t sensor_init(int adc_gpio, int power_gpio);`
  - `esp_err_t sensor_read_raw(uint16_t *out);` — moyenne de 32 lectures, alimentation pulsée
  - `esp_err_t sensor_read_pct(const calibration_t *cal, uint8_t *out_pct);`
  - `typedef struct { uint16_t raw_sec; uint16_t raw_humide; } calibration_t;`
  - `esp_err_t calibration_save(const calibration_t *c);` / `calibration_load(calibration_t *c);`

- [ ] **Step 1: Écrire le test de la lecture filtrée (host, avec un ADC factice)**

```c
void test_moyenne_ignore_lectures_aberrantes(void);
/* fournit 30 lectures à 2000, une à 0, une à 4095
   attend une moyenne entre 1900 et 2100 */
void test_valeur_saturee_est_une_erreur(void);
/* toutes lectures = 0 ou 4095 => ESP_ERR_INVALID_RESPONSE */
```

- [ ] **Step 2: Lancer, vérifier l'échec**

Run: `cd node && idf.py --preview set-target linux build 2>&1 | tail -5`

- [ ] **Step 3: Implémenter la lecture**

Alimenter via `power_gpio` (haut, attendre 10 ms), 32 lectures espacées de 2 ms,
**écarter min et max**, moyenne le reste. Couper l'alimentation. Si toutes les lectures
sont ≤ 100 ou ≥ 3995 → `ESP_ERR_INVALID_RESPONSE` (capteur débranché / saturé).

- [ ] **Step 4: Faire passer les deux tests**

- [ ] **Step 5: Vérifier sur la carte avec le capteur**

Run: `cd node && idf.py -p COM3 flash monitor`
Expected: valeurs brutes stables à ±30 près, en l'air comme dans un verre d'eau ; le log
affiche `raw_air=2xxx raw_eau=1xxx`.

- [ ] **Step 6: Commit**

---

## Task 5: Nœud — pilotage de la pompe avec sécurité locale

**Files:**
- Create: `node/main/pompe.h`, `node/main/pompe.c`
- Modify: `node/main/main.c`

**Interfaces:**
- Consumes: `sensor_read_pct`.
- Produces:
  - `typedef void (*pompe_progress_cb)(uint8_t pct);`
  - `esp_err_t pompe_init(int gpio);`
  - `esp_err_t pompe_fermer_force(void);` — appelée **au boot avant tout**
  - `esp_err_t pompe_arroser(const calibration_t *cal, uint16_t seuil_arret, uint8_t max_s, pompe_progress_cb cb, uint8_t *pct_final);`
  - `#define POMPE_MAX_S 15`

- [ ] **Step 1: Écrire les trois tests de sécurité (host, capteur factice)**

```c
void test_arret_sur_seuil_atteint(void);       /* pct monte au-dessus du seuil => arrêt < max_s */
void test_arret_sur_plafond_dur(void);         /* pct ne bouge pas => arrêt à max_s */
void test_arret_si_humidite_ne_bouge_pas(void);/* delta < 1 point sur 5 s => arrêt + code erreur */
```

- [ ] **Step 2: Lancer, vérifier l'échec**

- [ ] **Step 3: Implémenter**

Fermer le GPIO, mesurer une fois (`pct_debut`), ouvrir, boucler à 1 Hz : mesurer, si
`pct >= seuil_arret` → arrêt ; si `i >= max_s` → arrêt ; si `i == 5` et
`pct - pct_debut < 1` → arrêt avec `ESP_ERR_TIMEOUT`. Toujours fermer le GPIO avant de sortir.

- [ ] **Step 4: Faire passer les trois tests**

- [ ] **Step 5: Vérifier au montage réel — la pompe se coupe seule**

Run: `idf.py -p COM3 flash monitor`
Expected: la pompe tourne, le log montre la remontée de %, puis `pompe fermee apres Ns`.
Débrancher le capteur en cours → arrêt immédiat après 5 s avec `esp_err`.

- [ ] **Step 6: Commit**

---

## Task 6: Nœud — deep-sleep, Wi-Fi, MQTT QoS 1

**Files:**
- Create: `node/main/net.h`, `node/main/net.c`
- Create: `node/main/main.c` (réécriture de la boucle)
- Create: `components/arrosage_common/include/mqtt_topics.h`

**Interfaces:**
- Consumes: `auth_*` (Task 3), `pot_config_t` (Task 2).
- Produces:
  - `esp_err_t net_connect(void);` — Wi-Fi + SNTP + MQTT
  - `esp_err_t net_publish_etat(uint8_t pct, uint8_t errors, const pot_config_t *cfg);` — QoS 1, attend PUBACK
  - `esp_err_t net_read_consigne(char *buf, size_t len);` — lit le retained, timeout 10 s
  - `esp_err_t net_sleep(uint32_t seconds);` — jamais appelée si pompe ouverte

- [ ] **Step 1: Écrire le test du garde-fou de sommeil**

```c
void test_sleep_refuse_si_pompe_ouverte(void);
/* pompe_get_etat() == OUVERTE => net_sleep retourne ESP_ERR_INVALID_STATE
   et esp_deep_sleep_start() n'est pas appelée (compteur espion) */
```

- [ ] **Step 2: Lancer, vérifier l'échec**

- [ ] **Step 3: Implémenter la connexion**

Wi-Fi STA depuis NVS, **SNTP en premier** (`pool.ntp.org`, attendre `esp_sntp` valide, timeout 10 s),
puis MQTT (client id = `pot-<mac>`, user = mac, pass = clef dérivée, LWT sur `pot/<mac>/lwt`).
`net_publish_etat` utilise QoS 1 et attend le PUBACK avant de rendre la main.
`net_sleep` vérifie `pompe_get_etat() == FERMEE` **et** retourne une erreur sinon.

- [ ] **Step 4: Faire passer le test**

- [ ] **Step 5: Vérifier la consommation réelle et le message reçu**

Run: `idf.py -p COM3 flash monitor`, broker de test `test.mosquitto.org`
Expected: message reçu par `mosquitto_sub -t 'pot/+/etat'` ; au multimètre, courant moyen
≤ 5 mA hors publication.

- [ ] **Step 6: Commit**

---

## Task 7: Maître — broker MQTT, serveur HTTP, UI depuis SPIFFS, token Bearer

**Files:**
- Create: `master/main/broker.c`, `master/main/http_server.c`, `master/main/main.c` (modify)
- Create: `www/index.html`, `www/app.js`, `www/style.css` (dérivés du mockup validé)
- Create: `master/CMakeLists.txt` (add SPIFFS image)

**Interfaces:**
- Consumes: nothing device-specific.
- Produces:
  - `esp_err_t http_start(void);`
  - `esp_err_t bearer_check(httpd_req_t *req);` — `ESP_ERR_INVALID_STATE` si absent/faux
  - `bool spiffs_mount(void);` montage de `www` sur `/www`

- [ ] **Step 1: Écrire le test du token**

Exporter `bearer_check` en fonction pure prenant `const char *header` pour pouvoir la tester.
```c
void test_bearer_refuse_absent(void);
void test_bearer_refuse_faux(void);
void test_bearer_accepte_valide(void);
```

- [ ] **Step 2–4: Tests puis implémentation, puis tests verts**

- [ ] **Step 5: Vérifier l'UI réellement servie**

Run: `idf.py -p COM3 flash monitor`, puis dans un navigateur `http://arrosage-maitre.local/`
Expected: la page s'affiche ; sans `Authorization` l'API `/api/etat` renvoie **401** ;
avec le token, **200 + JSON**.

- [ ] **Step 6: Commit**

---

## Task 8: Maître — décision d'arrosage, retained, base d'espèces

**Files:**
- Create: `master/main/decide.h`, `master/main/decide.c`
- Create: `www/especes.json`
- Create: `master/main/especes.c`
- Create: `master/main/test/` (tests host de `decide.c`)

**Interfaces:**
- Consumes: `pot_config_t`, `net_*`.
- Produces:
  - `typedef enum { ACTION_RIEN, ACTION_ARROSER, ACTION_SKIP_MAJ } action_t;`
  - `action_t decide_action(const pot_config_t *cfg, uint8_t pct, bool maj_due);`
  - `esp_err_t especes_lookup(uint8_t id, char *nom, size_t len, uint16_t *seuil_arrosage, uint16_t *seuil_arret);`

- [ ] **Step 1: Écrire les tests**

```c
void test_arrose_sous_le_seuil(void);         /* pct=31, seuil=35 => ACTION_ARROSER */
void test_n_arrose_pas_dans_l_hysteresis(void);/* pct=40, seuil_arrosage=35, seuil_arret=45 => RIEN */
void test_maj_prioritaire_sur_arrosage(void); /* maj_due => SKIP_MAJ même si sec */
void test_especes_couvre_les_requises(void);  /* basilic, menthe, ficus, orchidée, générique présentes */
```

- [ ] **Step 2–4: Tests, implémentation, tests verts**

`decide_action` : `maj_due` d'abord (priorité absolue), sinon `pct < seuil_arrosage` → ARROSER.

- [ ] **Step 5: Vérifier le scénario complet avec un faux nœud**

Run: `mosquitto_pub -t pot/AA/etat -m '{"pct":31}'` contre le maître
Expected: le maître publie `pot/AA/consigne` = `{"action":"arrose"}`, journalise, et
avec `maj_due` vrai publie `{"action":"skip"}`.

- [ ] **Step 6: Commit**

---

## Task 9: Provisioning SoftAP, annonce UDP, appairage

**Files:**
- Create: `components/arrosage_prov/prov.c`, `include/prov.h`
- Create: `components/arrosage_prov/www/prov.html`
- Create: `master/main/pairing.c`
- Modify: `node/main/main.c`, `master/main/http_server.c`

**Interfaces:**
- Consumes: `auth_derive_key`, `config_*`.
- Produces:
  - `esp_err_t prov_start_ap(const char *ssid_suffix);`
  - `esp_err_t prov_annonce_udp(uint16_t port);` — broadcast `{"mac":"..","nom":"..","v":"0.1.0"}`
  - `esp_err_t pairing_handle_announce(const char *json);` — côté maître, retourne `ESP_OK` si nouveau
  - `esp_err_t pairing_envoyer_clef(const char *mac, uint32_t code);`

- [ ] **Step 1: Écrire les tests**

```c
void test_annonce_rejette_json_sans_mac(void);
void test_annonce_accepte_un_nouveau_noeud(void);
void test_paire_rejette_un_code_faux(void);   /* code != généré => ESP_ERR_INVALID_STATE */
```

- [ ] **Step 2–4: Tests, implémentation, tests verts**

- [ ] **Step 5: Vérifier le parcours réel**

Run: nœud effacé (`idf.py erase-flash flash`), maître allumé
Expected: le nœud ouvre `Pot-XXXXXX`, la page captive s'affiche, après saisie du Wi-Fi
il s'annonce ; le maître affiche « nouveau pot » ; l'appairage avec le code correct
enregistre la clef et le nœud publie son premier état.

- [ ] **Step 6: Commit**

---

## Task 10: OTA — signature, rollback, créneaux, vérification GitHub sur le maître

**Files:**
- Create: `components/arrosage_ota/ota.c`, `include/ota.h`
- Create: `master/main/ota_github.c`
- Create: `master/main/maintenance.c`
- Modify: `node/main/main.c`, `master/main/http_server.c`, `docs/ota.md`

**Interfaces:**
- Consumes: `auth_*`, `net_*`, `decide_action`.
- Produces:
  - `bool maintenance_dans_creneau(const maintenance_cfg_t *c, struct tm *now);`
  - `typedef struct { bool auto_on; uint8_t jours_mask; uint8_t h_debut; } maintenance_cfg_t;`
  - `esp_err_t ota_appliquer(const char *url, const char *sha256_attendu);`
  - `esp_err_t ota_marquer_valide(void);` — appelée après Wi-Fi + MQTT + config OK

- [ ] **Step 1: Écrire les tests du créneau (le piège du passage à minuit)**

```c
void test_creneau_jour_coche(void);          /* lun 02:30, jours={lun..ven}, h=2 => true */
void test_creneau_jour_non_coche(void);      /* sam 02:30 => false */
void test_creneau_avant_heure_debut(void);   /* lun 01:30 => false */
void test_creneau_jamais_pendant_arrosage(void);/* pompe ouverte => false même dans le créneau */
```

- [ ] **Step 2–4: Tests, implémentation, tests verts**

- [ ] **Step 5: Vérifier le cycle OTA complet, rollback compris**

Run: publier une v0.1.1 sur le maître, forcer un firmware volontairement cassé sur la v0.1.2
Expected: v0.1.1 s'applique et reste ; v0.1.2 redémarre, ne monte pas le Wi-Fi,
**revient seule** en v0.1.1. Journal côté maître : `rollback detecte`.

- [ ] **Step 6: Vérifier qu'un OTA ne démarre jamais pendant un arrosage**

Run: lancer un arrosage, entrer dans le créneau
Expected: le log du maître montre `maj reportee : arrosage en cours`, puis l'OTA démarre
au cycle suivant.

- [ ] **Step 7: Commit**

---

## Auto-revue

- Couverture de la spec : §4.1 (T6), §4.2 (T5), §4.3 (T8 — mode dégradé à ajouter en T8,
  voir note), §4.4 (T7), §4.5 (T6), §6 (T9), §7 (T3, T7), §8 (T10 + T1), §9 (T4, T5), §10 (T7).
- **Note d'écart** : le mode dégradé autonome (§4.3) n'a pas de tâche dédiée ; il est ajouté
  en fin de Task 8 sous forme d'un test `test_noeud_autonome_apres_3_echecs`. À traiter
  explicitement à l'exécution de la tâche.
- Types cohérents : `pot_config_t`, `calibration_t`, `action_t`, `maintenance_cfg_t` définis une fois.
