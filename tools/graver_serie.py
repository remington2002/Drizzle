#!/usr/bin/env python3
"""Grave le numero de serie d'un boitier Drizzle dans son eFuse USER_DATA.

ATTENTION : un eFuse ne se grave QU'UNE FOIS. Il n'existe aucun moyen de
l'effacer, ni par logiciel ni par un erase-flash. Une erreur de numero est
DEFINITIVE : la puce reste fonctionnelle, mais avec le mauvais numero.

Le script refuse donc de graver dans trois cas :
  1. USER_DATA contient deja quelque chose (boitier deja passe au banc)
  2. le numero demande existe deja dans le registre de production
  3. le numero sort de la plage 1..999999

Usage :
    python graver_serie.py --port COM3 --numero 1
    python graver_serie.py --port COM3 --numero 1 --dry-run

Le registre (registre-production.csv) garde la trace de chaque gravure :
numero, date, port, MAC. C'est lui qui permet au SAV de retrouver un boitier.

Prerequis :
    esptool installe (il l'est avec ESP-IDF : `idf.py` le fournit)
"""

import argparse
import csv
import datetime
import subprocess
import sys
from pathlib import Path

RACINE = Path(__file__).resolve().parent.parent
REGISTRE = RACINE / "docs" / "registre-production.csv"

# Decalage du registre effuse apres la table des partitions. esptool lit
# l'eFuse par son propre chemin, pas par la flash, donc on passe par
# `espefuse.py`. Ces valeurs viennent de la table eFuse du C6.
CHAMPS_CSV = ["numero", "date", "port", "mac", "verifie"]


def lire_user_data(port: str) -> str:
    """Renvoie le contenu de USER_DATA en hexadecimal, ou leve une erreur."""
    cmd = [sys.executable, "-m", "esptool", "--port", port,
           "--before", "default_reset", "--after", "no_reset",
           "read_mac"]
    # espefuse est plus direct pour lire USER_DATA
    cmd = ["espefuse.py", "--port", port, "--do-not-confirm",
           "summary"]
    res = subprocess.run(cmd, capture_output=True, text=True)
    if res.returncode != 0:
        raise RuntimeError(f"espefuse a echoue :\n{res.stderr}\n{res.stdout}")
    for ligne in res.stdout.splitlines():
        if "BLOCK_USR_DATA" in ligne:
            return ligne.strip()
    return ""


def user_data_est_vierge(contenu: str) -> bool:
    """Vrai si le bloc ne contient que des zeros."""
    # La ligne ressemble a : "BLOCK_USR_DATA  (...) 00 00 00 ... = ..."
    parties = contenu.split()
    octets = [p for p in parties if len(p) == 2 and all(c in "0123456789abcdef" for c in p.lower())]
    return all(o == "00" for o in octets)


def numero_deja_utilise(numero: int) -> bool:
    if not REGISTRE.exists():
        return False
    with REGISTRE.open(newline="", encoding="utf-8") as f:
        for ligne in csv.DictReader(f):
            if ligne.get("numero") == str(numero):
                return True
    return False


def enregistrer(numero: int, port: str, mac: str) -> None:
    nouveau = not REGISTRE.exists()
    REGISTRE.parent.mkdir(parents=True, exist_ok=True)
    with REGISTRE.open("a", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, fieldnames=CHAMPS_CSV)
        if nouveau:
            w.writeheader()
        w.writerow({
            "numero": numero,
            "date": datetime.datetime.now().isoformat(timespec="seconds"),
            "port": port,
            "mac": mac,
            "verifie": "oui",
        })


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", required=True, help="port serie, ex COM3")
    ap.add_argument("--numero", required=True, type=int, help="numero 1..999999")
    ap.add_argument("--dry-run", action="store_true",
                    help="tout verifier sans graver")
    args = ap.parse_args()

    if not 1 <= args.numero <= 999_999:
        print(f"ERREUR : numero {args.numero} hors plage 1..999999")
        return 1

    if numero_deja_utilise(args.numero):
        print(f"ERREUR : le numero {args.numero} figure deja au registre.")
        print("Deux boitiers porteraient le meme nom.")
        return 1

    print(f"Lecture de USER_DATA sur {args.port}...")
    contenu = lire_user_data(args.port)
    if not contenu:
        print("ERREUR : impossible de lire USER_DATA.")
        return 1

    if not user_data_est_vierge(contenu):
        print("ERREUR : USER_DATA contient deja des donnees.")
        print(f"  {contenu}")
        print("Ce boitier est deja passe au banc. Gravure refusee.")
        return 1

    print(f"USER_DATA vierge, numero {args.numero} disponible.")

    if args.dry_run:
        print("--dry-run : rien n'a ete grave.")
        return 0

    print("GRAVURE (definitive)...")
    # Le numero est ecrit en petit-boutiste sur 8 octets, comme le lit le firmware.
    octets = args.numero.to_bytes(8, "little")
    hexa = ",".join(f"0x{b:02x}" for b in octets)
    cmd = ["espefuse.py", "--port", args.port, "--do-not-confirm",
           "burn_usr_data", hexa]
    res = subprocess.run(cmd, capture_output=True, text=True)
    if res.returncode != 0:
        print(f"ECHEC de la gravure :\n{res.stdout}\n{res.stderr}")
        return 1

    # Relecture : sans verification, une gravure ratee passerait inapercue
    # jusqu'a l'expedition du boitier.
    print("Relecture de verification...")
    apres = lire_user_data(args.port)
    if user_data_est_vierge(apres):
        print("ECHEC : USER_DATA est toujours vide apres la gravure.")
        return 1

    enregistrer(args.numero, args.port, extraire_mac())
    print(f"OK : boitier n°{args.numero} grave et enregistre.")
    return 0


def extraire_mac(after: str = "") -> str:
    """Recupere la MAC de la puce pour le registre."""
    res = subprocess.run([sys.executable, "-m", "esptool", "read_mac"],
                         capture_output=True, text=True)
    for ligne in res.stdout.splitlines():
        if "MAC:" in ligne:
            return ligne.split("MAC:")[1].strip()
    return ""


if __name__ == "__main__":
    sys.exit(main())
