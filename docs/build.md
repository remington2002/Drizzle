# Build et flash

## Environnement

ESP-IDF **v5.4** installé hors du lecteur système (l'outillage occupe plusieurs
gigaoctets et n'a rien à faire sur `C:`). L'arborescence ressemble à :

```
<IDF>\frameworks\esp-idf      le framework
<IDF>\tools\                  riscv32-esp-elf, cmake, ninja, openocd, ccache
<IDF>\python_env\             venv Python dédié
```

### Ne pas lancer idf.py directement depuis git-bash

`idf.py` refuse de tourner quand il détecte MSYS (`MSYSTEM` défini), et `export.bat`
ne s'applique pas dans un sous-shell bash. Passer par un wrapper `.bat` qui nettoie
le PATH, appelle `export.bat`, se place dans le projet puis transmet la commande :

```bash
<IDF>/idf.bat "<chemin-du-projet>/node" build
<IDF>/idf.bat "<chemin-du-projet>/node" -p <port> flash monitor
<IDF>/idf.bat "<chemin-du-projet>/master" set-target esp32c6
```

Sous PowerShell ou `cmd`, `idf.py` fonctionne directement une fois `export.bat`
exécuté.

## Cible

ESP32-C6FH4, flash 4 MB, port série USB-Serial/JTAG natif (numéro de COM variable
selon la machine et le nombre de cartes branchées).

## Table de partitions

`partitions.csv` à la racine, référencé par les deux apps via
`CONFIG_PARTITION_TABLE_CUSTOM_FILENAME="../partitions.csv"`.

**Piège :** ce chemin est relatif au **dossier du projet** (`node/`, `master/`), pas
à la racine du dépôt. D'où le `../`. Avec un chemin absolu, la configuration échoue
silencieusement et ESP-IDF retombe sur la table par défaut (`factory, 1M`) — sans
message d'erreur bloquant.

Vérification :

```bash
<IDF>/idf.bat "<chemin-du-projet>/node" partition-table
```

Doit afficher `ota_0 0x20000 1536K` et `ota_1 0x1a0000 1536K`.

## Piège : sdkconfig.defaults n'est lu qu'une fois

`sdkconfig.defaults` n'est consommé que si `sdkconfig` n'existe pas. Après une
modification des defaults :

```bash
rm node/sdkconfig master/sdkconfig
<IDF>/idf.bat "<chemin-du-projet>/node" set-target esp32c6
```

## Flash

```bash
<IDF>/idf.bat "<chemin-du-projet>/node" -p <port> flash
```

Le nœud se flashe sur `ota_0` (0x20000). `otadata` est écrit : au premier boot
sans `esp_ota_mark_app_valid_cancel_rollback()`, le bootloader reviendra à l'autre
slot. C'est voulu (Task 10).

## Adresse du maître côté nœud

Aucune adresse n'est écrite dans le dépôt : c'est une donnée privée, et un kit
vendu n'en a pas. Le nœud **demande au réseau** qui est le maître au démarrage
(voir `docs/decouverte.md`).

Pour un banc de test sans maître joignable, une adresse peut être imposée à la
compilation :

```bash
DRIZZLE_MAITRE=192.168.1.50 <IDF>/idf.bat "<chemin-du-projet>/node" build
```

La valeur ne vit que dans le binaire local, et ne sert qu'en dernier recours si
la diffusion échoue.

## Vérification du boot

```bash
<IDF>/idf.bat "<chemin-du-projet>/node" -p <port> monitor
```

Sortie attendue :

```
boot.esp32c6: SPI Flash Size : 4MB
boot:  3 ota_0  OTA app  00 10 00020000 00180000
boot:  4 ota_1  OTA app  00 11 001a0000 00180000
boot: Loaded app from partition at offset 0x20000
node: arrosage 0.1.0
```

Pour lire le port **sans réinitialiser la carte** (utile pendant un test), `tools/lire_serie.py`
abaisse DTR et RTS avant d'ouvrir le port : `idf.py monitor` provoque un redémarrage
et efface les messages qu'on cherchait.
