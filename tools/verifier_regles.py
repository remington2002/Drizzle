#!/usr/bin/env python3
"""Verifie les regles du projet qui ne doivent jamais dependre de la vigilance.

Chaque controle ici correspond a une erreur qui a reellement existe :

1. `decide_action` recoit un booleen en dur. Le garde-fou « pas d'arrosage
   pendant une mise a jour » a dormi des semaines dans decide.c parce que les
   deux appelants passaient `false`. La regle est maintenant : l'appel passe
   toujours le verrou (`maj_arrosage_verrouille()`), jamais une constante.

2. Une installation OTA qui ne pose pas le verrou d'arrosage. Si du code
   declenche un flash sans suspendre l'arrosage, il doit etre refuse a la
   compilation de la release arguments en main.

  python tools/verifier_regles.py
"""

import os
import subprocess
import re
import sys

RACINE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MAITRE = os.path.join(RACINE, "master", "main")


def fichiers_c():
    for nom in sorted(os.listdir(MAITRE)):
        if nom.endswith(".c"):
            yield nom, os.path.join(MAITRE, nom)


def fichiers_textes():
    """Tous les fichiers suivis par git que l'on attend en texte."""
    sortie = subprocess.run(["git", "ls-files"], cwd=RACINE, capture_output=True,
                            encoding="utf-8", errors="replace")
    for nom in sortie.stdout.splitlines():
        if nom.endswith((".c", ".h", ".py", ".html", ".md", ".txt", ".json", ".csv")):
            chemin = os.path.join(RACINE, nom)
            if os.path.isfile(chemin):
                yield nom, chemin


def main():
    erreurs = []

    # Regle 0 : aucun octet NUL dans un fichier source.
    # Un `'\0'` ecrit par un script peut arriver comme un VRAI octet NUL : le
    # compilateur l'accepte (c'est la meme chose en C), mais le fichier devient
    # binaire pour grep, diff et git -- les recherches suivantes deviennent
    # aveugles sans que rien ne le signale.
    for nom, chemin in fichiers_textes():
        with open(chemin, "rb") as f:
            donnees = f.read()
        if b"\x00" in donnees:
            erreurs.append(f"{nom} : octet NUL dans un fichier source "
                           f"(ecrire les deux caracteres \\0, pas l'octet)")

    for nom, chemin in fichiers_c():
        with open(chemin, encoding="utf-8", errors="replace") as f:
            texte = f.read()

        # Regle 1 : le booleen de mise a jour ne doit pas etre une constante.
        if nom != "decide.c":
            for m in re.finditer(r"decide_action\s*\(([^;]*?)\)\s*;", texte, re.S):
                appel = m.group(1)
                if re.search(r",\s*(true|false|0|1)\s*[,)]?\s*$", appel):
                    ligne = texte[: m.start()].count("\n") + 1
                    erreurs.append(
                        f"{nom}:{ligne} : decide_action avec un booleen en dur "
                        f"(passer maj_arrosage_verrouille())")

        # Regle 2 : toute installation OTA pose le verrou d'arrosage.
        if re.search(r"esp_https_ota|esp_ota_begin", texte):
            if "maj_verrouiller_arrosage" not in texte:
                erreurs.append(
                    f"{nom} : flash/OTA sans maj_verrouiller_arrosage() -- "
                    f"une pompe peut tourner pendant l'ecriture de la flash")

    if erreurs:
        print("REGLES VIOLEES")
        for e in erreurs:
            print("  -", e)
        return 1

    print("regles respectees : verrou d'arrosage branche, aucun flash sans suspension")
    return 0


if __name__ == "__main__":
    sys.exit(main())
