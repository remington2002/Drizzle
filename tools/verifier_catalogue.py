#!/usr/bin/env python3
"""Verifie le catalogue publie : c'est la source de verite, il doit etre juste.

Ces controles vivaient dans les tests C, quand le catalogue etait une table
compilee dans le firmware. Ils sont ici depuis que le boitier ne garde plus
aucune espece : verifier le JSON verifie la vraie source, alors que les tests C
ne faisaient que relire une copie -- et une copie peut diverger.

  python tools/verifier_catalogue.py
"""

import io
import json
import os
import subprocess
import sys
import tempfile

RACINE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# Les plantes qu'on trouve reellement dans un appartement. Si l'une disparait,
# l'utilisateur ne peut plus choisir sa plante.
REQUISES = [
    "generique", "cactus", "plante-grasse", "aloe", "sansevieria", "zz",
    "pothos", "monstera", "ficus-lyrata", "chlorophytum",
    "spathiphyllum", "aglaonema", "dracaena", "fougere",
    "calathea", "maranta", "basilic", "menthe",
]

PROFILS = {"rare", "faible", "modere", "frequent", "constant"}
LUMIERES = {"ombre", "mi-ombre", "lumiere indirecte", "soleil"}


def erreur(liste, message):
    liste.append(message)


def main():
    chemin = os.path.join(RACINE, "catalogue", "especes.json")
    with io.open(chemin, encoding="utf-8") as f:
        doc = json.load(f)

    especes = doc.get("especes", [])
    erreurs = []

    if not especes:
        erreur(erreurs, "catalogue vide")

    ids, noms = set(), set()
    for e in especes:
        nom = e.get("nom", "")
        prefixe = f"espece {e.get('id')} ({nom!r})"

        if not isinstance(e.get("id"), int) or not (0 <= e["id"] <= 0xFFFF):
            erreur(erreurs, f"{prefixe} : id invalide")
        if e.get("id") in ids:
            erreur(erreurs, f"{prefixe} : id en double")
        ids.add(e.get("id"))

        if not nom:
            erreur(erreurs, f"{prefixe} : nom vide")
        if any(c in nom for c in "|\n"):
            erreur(erreurs, f"{prefixe} : caractere interdit dans le nom")
        if nom in noms:
            erreur(erreurs, f"{prefixe} : nom en double")
        noms.add(nom)

        if not e.get("libelle"):
            erreur(erreurs, f"{prefixe} : libelle manquant")

        a, b = e.get("seuil_arrosage"), e.get("seuil_arret")
        if not isinstance(a, int) or not isinstance(b, int):
            erreur(erreurs, f"{prefixe} : seuils manquants")
        elif not (0 <= a < b <= 100):
            # Un seuil d'arrosage au-dessus du seuil d'arret ferait arroser
            # puis s'arreter immediatement : la plante serait noyee par cycles.
            erreur(erreurs, f"{prefixe} : seuils incoherents ({a} / {b})")

        if e.get("profil") not in PROFILS:
            erreur(erreurs, f"{prefixe} : profil inconnu {e.get('profil')!r}")
        if e.get("lumiere") not in LUMIERES:
            erreur(erreurs, f"{prefixe} : lumiere inconnue {e.get('lumiere')!r}")

    for nom in REQUISES:
        if nom not in noms:
            erreur(erreurs, f"espece requise absente du catalogue : {nom}")

    # Les fichiers servis doivent correspondre au JSON : un index oublie ferait
    # apparaitre une espece supprimee, ou disparaitre une espece ajoutee.
    with tempfile.TemporaryDirectory() as tmp:
        subprocess.run([sys.executable,
                        os.path.join(RACINE, "tools", "decouper_catalogue.py"),
                        chemin, "--sortie", tmp],
                       check=True, capture_output=True)
        for sous in ("index", "especes"):
            attendus = set(os.listdir(os.path.join(tmp, sous)))
            reels = set(os.listdir(os.path.join(RACINE, "catalogue", sous)))
            manquants = attendus - reels
            orphelins = reels - attendus
            for f in sorted(manquants)[:5]:
                erreur(erreurs, f"catalogue/{sous}/{f} manquant (relancer decouper_catalogue.py)")
            for f in sorted(orphelins)[:5]:
                erreur(erreurs, f"catalogue/{sous}/{f} obsolete (relancer decouper_catalogue.py)")
        for nom in ("info.json",):
            if not os.path.exists(os.path.join(RACINE, "catalogue", nom)):
                erreur(erreurs, f"catalogue/{nom} manquant")

    if erreurs:
        print("CATALOGUE INVALIDE")
        for m in erreurs[:20]:
            print("  -", m)
        return 1

    print(f"catalogue valide : {len(especes)} especes, version {doc.get('version')}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
