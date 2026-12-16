"""Controle de style du code C.

Le style se discute en relecture et jamais en machine : sans verificateur, deux
personnes formatent differemment le meme fichier, chaque commit melange de la
mise en forme et du fond, et les remarques de relecture portent sur des espaces
au lieu de porter sur le code.

Ce script compare chaque source au `.clang-format` du depot et refuse toute
difference. Il n'impose rien de nouveau : les regles du fichier decrivent le
code deja ecrit (4 espaces, accolades attachees, pointeur a droite).

Appele par tools/publier_release.py : une version mal formatee ne se publie pas.
"""

import glob
import os
import shutil
import subprocess
import sys

RACINE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# Hors du champ : les stubs des tests hote imitent des en-tetes ESP-IDF, ils ne
# suivent pas le style du firmware. Les sources listees sont celles que git
# suit -- un fichier apparu dans build/ ne doit pas faire echouer le controle.
EXCLUS = ("tests/host/stubs/", "build/", "/managed_components/")


def clang_format():
    """Chemin de clang-format : d'abord celui de l'environnement ESP-IDF (il est
    deja installe la pour le support de l'editeur), ensuite le PATH."""
    for motif in (
        "E:/Espressif/python_env/*/Scripts/clang-format.exe",
        "E:/Espressif/python_env/*/Scripts/clang-format",
    ):
        trouves = sorted(glob.glob(motif))
        if trouves:
            return trouves[-1]
    return shutil.which("clang-format")


def sources():
    """Fichiers .c/.h suivis par git, hors exclusions."""
    try:
        out = subprocess.run(
            ["git", "ls-files", "*.c", "*.h"],
            cwd=RACINE, capture_output=True, text=True, check=True,
        ).stdout
    except (subprocess.CalledProcessError, FileNotFoundError):
        # Pas de git : on se rabat sur le disque, quitte a voir build/.
        out = "\n".join(
            os.path.relpath(p, RACINE).replace("\\", "/")
            for p in glob.glob(os.path.join(RACINE, "**", "*.[ch]"), recursive=True)
        )

    fichiers = []
    for ligne in out.splitlines():
        chemin = ligne.strip().replace("\\", "/")
        if not chemin or any(e in chemin for e in EXCLUS):
            continue
        fichiers.append(chemin)
    return fichiers


def main():
    outil = clang_format()
    if outil is None:
        print("STYLE NON VERIFIE : clang-format introuvable.")
        print("  installer : <python de l'env ESP-IDF> -m pip install clang-format")
        return 2

    fichiers = sources()
    if not fichiers:
        print("STYLE NON VERIFIE : aucune source trouvee.")
        return 2

    # --dry-run --Werror : clang-format sort en erreur des qu'un fichier
    # changerait, sans rien ecrire. C'est le seul mode qui puisse servir de
    # garde-fou ; `-i` reformaterait en silence et personne ne verrait rien.
    proc = subprocess.run(
        [outil, "--style=file", "--dry-run", "--Werror", *fichiers],
        cwd=RACINE, capture_output=True, text=True,
    )

    if proc.returncode == 0:
        print(f"style respecte : {len(fichiers)} fichiers conformes au .clang-format")
        return 0

    print("STYLE NON CONFORME")
    # La sortie de clang-format liste « fichier:ligne:colonne: error: ... ».
    # On la donne telle quelle : c'est elle qui dit quoi corriger.
    for ligne in (proc.stdout + proc.stderr).splitlines():
        if ligne.strip():
            print("  ", ligne[:200])
    print("  corriger : ./tools/formater.sh")
    return 1


if __name__ == "__main__":
    sys.exit(main())
