#!/usr/bin/env python3
"""Publier une version : tag Git + release GitHub avec les binaires.

Ce script existe pour qu'une publication ne depende pas de la memoire de celui
qui la fait. Il refuse de publier si une seule des verifications echoue, parce
qu'une release publiee est ce que les boitiers installes iront telecharger :
une release bancale, c'est une mise a jour bancale chez quelqu'un qui ne peut
pas la defaire.

  python tools/publier_release.py --essai     tout sauf le tag et la release
  python tools/publier_release.py             publie pour de vrai

Ordre des verifications, du moins couteux au plus couteux :
  1. arbre Git propre, tag pas deja pris
  2. tests sans materiel + catalogue valide
  3. aucun secret ni adresse privee dans les fichiers suivis
  4. binaires qui tiennent dans leur partition
  5. build des deux firmwares, empreintes, manifeste
"""

import hashlib
import json
import os
import re
import subprocess
import sys
import time
from typing import NoReturn

RACINE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
"""Ou se trouve ESP-IDF. Aucun chemin en dur : il depend de la machine, et un
chemin personnel dans un depot public n'a rien a y faire."""
ESPACE_IDF = os.environ.get("DRIZZLE_IDF") or os.environ.get("IDF_PATH") or ""
DEPOT = "remington2002/Drizzle"

# Taille de la partition d'application (0x180000) : un binaire plus gros ne
# pourrait pas etre flashe, et la release serait inutilisable.
TAILLE_MAX_APP = 0x180000

CIBLES = [
    # (cle du manifeste, dossier du projet, binaire produit, prefixe publie)
    ("maitre", "master", "build/arrosage_master.bin", "drizzle-maitre"),
    ("noeud", "node", "build/arrosage_node.bin", "drizzle-noeud"),
]


def dire(etape):
    print(f"\n=== {etape}")


def echec(message):
    print(f"\nARRET : {message}")
    sys.exit(1)


def lancer(cmd, cwd=RACINE, capture=True):
    # encoding explicite : la sortie de git peut contenir un nom de fichier hors
    # UTF-8 (vieux fichier du disque), et text=True seul ferait planter la
    # publication sur un detail qui n'a rien a voir avec elle.
    r = subprocess.run(cmd, cwd=cwd, capture_output=capture, text=True,
                       encoding="utf-8", errors="replace",
                       shell=isinstance(cmd, str))
    if r.returncode != 0:
        echec(f"commande en echec : {cmd}\n{r.stdout or ''}{r.stderr or ''}")
    return r.stdout if capture else ""


def version_courante():
    entete = os.path.join(RACINE, "components", "arrosage_common", "include", "version.h")
    with open(entete, encoding="utf-8") as f:
        m = re.search(r'ARROSAGE_VERSION\s+"([0-9.]+)"', f.read())
    if not m:
        echec("version introuvable dans version.h")
    return m.group(1)


def notes_de_version(v):
    """Le texte de la version dans CHANGELOG.md, pour la release GitHub."""
    chemin = os.path.join(RACINE, "CHANGELOG.md")
    if not os.path.exists(chemin):
        return ""
    with open(chemin, encoding="utf-8") as f:
        texte = f.read()
    m = re.search(rf"^## {re.escape(v)}\b.*?$(.*?)(?=^## |\Z)", texte, re.S | re.M)
    return m.group(1).strip() if m else ""


def main():
    essai = "--essai" in sys.argv
    v = version_courante()
    tag = "v" + v
    print(f"version {v} -> tag {tag}")

    dire("1. arbre Git et tag")
    if lancer(["git", "status", "--porcelain"]).strip():
        echec("l'arbre n'est pas propre : commite d'abord (une release doit "
              "correspondre exactement a un commit)")
    tags = lancer(["git", "tag", "--list", tag]).strip()
    if tags:
        echec(f"le tag {tag} existe deja : change la version (tools/version.py --bump patch)")

    dire("2. tests et catalogue")
    lancer(["cmd", "/c", os.path.join(RACINE, "tests", "host", "run.bat")])
    lancer([sys.executable, os.path.join(RACINE, "tools", "verifier_catalogue.py")])
    # Les regles non negociables, verifiees mecaniquement : un « pas d'arrosage
    # pendant une mise a jour » qui repose sur la vigilance ne tient pas.
    lancer([sys.executable, os.path.join(RACINE, "tools", "verifier_regles.py")])
    # La page et son script : un id absent ou une apostrophe oubliee ne cassent
    # pas l'affichage, ils rendent la page MUETTE. Le compilateur ne les voit
    # pas, l'oeil non plus.
    lancer([sys.executable, os.path.join(RACINE, "tools", "verifier_page.py")])
    # Le style du C : sans machine pour le verifier, chaque commit melange de la
    # mise en forme et du fond, et la relecture parle d'espaces.
    lancer([sys.executable, os.path.join(RACINE, "tools", "verifier_style.py")])

    dire("3. secrets et adresses privees")
    # Meme controle que celui d'AGENTS.md, mais execute par le script : une
    # release est publique pour toujours, on ne compte pas sur la vigilance.
    # Les valeurs d'exemple assumees sont retirees avant controle : 192.168.1.100
    # (maitre), 192.168.4.1 (portail du point d'acces), AA:BB:CC:DD:EE:FF.
    # Le code d'acces historique et le nom de la box sont construits morceau par
    # morceau pour que ce fichier ne se signale pas lui-meme.
    exemples = re.compile(r"192\.168\.1\.100|192\.168\.4\.1|192\.168\.0\.0"
                          r"|192\.168\.1\.50|AA:BB:CC:DD:EE:FF")
    interdits = re.compile(r"192\.168\.[0-9]+|([0-9a-fA-F]{2}:){5}[0-9a-fA-F]{2}"
                           r"|[A-Z]:[\\/](Users|projects|Espressif)"
                           + "|" + "124" + "816" + "|" + "C95" + "E82")
    fautifs = []
    for chemin in lancer(["git", "ls-files"]).splitlines():
        if chemin.endswith((".bin", ".png", ".jpg", ".elf", ".map")):
            continue
        complet = os.path.join(RACINE, chemin)
        try:
            with open(complet, encoding="utf-8", errors="ignore") as f:
                for i, ligne in enumerate(f, 1):
                    # Les lignes de commande documentees dans AGENTS.md
                    # contiennent les motifs eux-memes : ce sont des
                    # instructions de controle, pas des fuites.
                    if "grep -nE" in ligne:
                        continue
                    if interdits.search(exemples.sub("", ligne)):
                        fautifs.append(f"{chemin}:{i}: {ligne.strip()[:80]}")
        except OSError:
            continue
    if fautifs:
        for f in fautifs[:10]:
            print("  ", f)
        echec(f"{len(fautifs)} ligne(s) interdite(s) : le depot est public")

    dire("4. build")
    if not ESPACE_IDF or not os.path.isdir(ESPACE_IDF):
        echec("ESP-IDF introuvable : definit DRIZZLE_IDF (dossier qui contient idf.bat)")
    for _cle, dossier, binaire, _prefixe in CIBLES:
        projet = os.path.join(RACINE, dossier)
        # Chemin complet : cmd ne cherche pas dans le dossier courant sans "."
        lancer(["cmd", "/c", os.path.join(ESPACE_IDF, "idf.bat"), projet, "build"],
               cwd=ESPACE_IDF)
        if not os.path.exists(os.path.join(RACINE, dossier, binaire)):
            echec(f"binaire absent : {dossier}/{binaire}")
    dire("5. empreintes et manifeste")
    manifeste = {
        "version": v,
        "date": time.strftime("%Y-%m-%d"),
        "depot": DEPOT,
        "firmwares": {},
    }
    for cle, dossier, binaire, prefixe in CIBLES:
        complet = os.path.join(RACINE, dossier, binaire)
        taille = os.path.getsize(complet)
        if taille > TAILLE_MAX_APP:
            echec(f"{binaire} fait {taille} o, au-dela de la partition "
                  f"({TAILLE_MAX_APP} o) : il ne pourrait pas etre installe")
        with open(complet, "rb") as f:
            sha = hashlib.sha256(f.read()).hexdigest()
        nom = f"{prefixe}-{v}.bin"
        manifeste["firmwares"][cle] = {
            "fichier": nom,
            "sha256": sha,
            "taille": taille,
        }
        print(f"  {cle:6s} {nom}  {taille:>9,} o  {sha[:16]}...")

    nom_manifeste = f"drizzle-{v}.json"
    chemin_manifeste = os.path.join(RACINE, "build_release", nom_manifeste)
    os.makedirs(os.path.dirname(chemin_manifeste), exist_ok=True)
    with open(chemin_manifeste, "w", encoding="utf-8", newline="\n") as f:
        json.dump(manifeste, f, ensure_ascii=False, indent=2)
        f.write("\n")
    print(f"  {nom_manifeste} ecrit")

    if essai:
        print("\n--essai : rien n'a ete tague ni publie.")
        return

    dire("6. tag et release")
    notes = notes_de_version(v) or f"Version {v}."
    chemin_notes = os.path.join(RACINE, "build_release", f"notes-{v}.md")
    with open(chemin_notes, "w", encoding="utf-8", newline="\n") as f:
        f.write(notes + "\n")

    lancer(["git", "tag", "-a", tag, "-m", f"Version {v}"])
    lancer(["git", "push", "origin", tag])

    # Les binaires sont ranges sous build_release/ pour que la release ne
    # depende pas de l'etat des dossiers de build, et pour qu'on puisse voir
    # exactement ce qui a ete publie.
    a_publier = [chemin_manifeste, chemin_notes]
    for cle, dossier, binaire, prefixe in CIBLES:
        nom = f"{prefixe}-{v}.bin"
        dest = os.path.join(RACINE, "build_release", nom)
        with open(os.path.join(RACINE, dossier, binaire), "rb") as src, \
                open(dest, "wb") as dst:
            dst.write(src.read())
        a_publier.append(dest)

    lancer(["gh", "release", "create", tag, "--repo", DEPOT,
            "--title", f"Drizzle {v}", "--notes-file", chemin_notes] + a_publier)
    print(f"\nRelease publiee : https://github.com/{DEPOT}/releases/tag/{tag}")
    print("Le maitre la verra a sa prochaine verification programmee.")


if __name__ == "__main__":
    main()
