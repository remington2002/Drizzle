# Build et flash

## Environnement

ESP-IDF **v5.4** installé sur **E:** (rien sur C:) :

```
E:\Espressif\frameworks\esp-idf      le framework
E:\Espressif\tools\                   riscv32-esp-elf, cmake, ninja, openocd, ccache
E:\Espressif\python_env\              venv Python dédié
```

### Ne pas utiliser idf.py directement depuis git-bash

`idf.py` refuse de tourner quand il détecte MSYS (`MSYSTEM` défini), et `export.bat`
ne s'applique pas dans un sous-shell bash. Utiliser le wrapper :

```bash
E:/Espressif/idf.bat "E:\projects\arrosage\node" build
E:/Espressif/idf.bat "E:\projects\arrosage\node" -p COM3 flash monitor
E:/Espressif/idf.bat "E:\projects\arrosage\master" set-target esp32c6
```

`idf.bat <projet> <commande idf.py>` : nettoie le PATH de MSYS, appelle `export.bat`,
`cd` dans le projet, lance la commande.

## Cible

ESP32-C6FH4, flash 4 MB, port COM3 (USB-Serial/JTAG natif).

## Table de partitions

`partitions.csv` à la racine, référencé par les deux apps via
`CONFIG_PARTITION_TABLE_CUSTOM_FILENAME="../partitions.csv"`.

**Piège :** ce chemin est relatif au **dossier du projet** (`node/`, `master/`), pas
à la racine du dépôt. D'où le `../`. Avec un chemin absolu, la configuration échoue
silencieusement et ESP-IDF retombe sur la table par défaut (`factory, 1M`) — sans
message d'erreur bloquant.

Vérification :
```bash
E:/Espressif/idf.bat "E:\projects\arrosage\node" partition-table
```
Doit afficher `ota_0 0x20000 1536K` et `ota_1 0x1a0000 1536K`.

## Piège : sdkconfig.defaults n'est lu qu'une fois

`sdkconfig.defaults` n'est consommé que si `sdkconfig` n'existe pas. Après une
modification des defaults :

```bash
rm node/sdkconfig master/sdkconfig
E:/Espressif/idf.bat "E:\projects\arrosage\node" set-target esp32c6
```

## Flash

```bash
E:/Espressif/idf.bat "E:\projects\arrosage\node" -p COM3 flash
```

Le node se flashe sur `ota_0` (0x20000). `otadata` est écrit : au premier boot
sans `esp_ota_mark_app_valid_cancel_rollback()`, le bootloader reviendra à l'autre
slot. C'est voulu (Task 10).

## Vérification du boot

`E:\Espressif\monitor_once.bat` ouvre COM3, réinitialise la carte et lit 8 s.
Sortie attendue :

```
boot.esp32c6: SPI Flash Size : 4MB
boot:  3 ota_0  OTA app  00 10 00020000 00180000
boot:  4 ota_1  OTA app  00 11 001a0000 00180000
boot: Loaded app from partition at offset 0x20000
node: arrosage 0.1.0
```
