#!/usr/bin/env python3
"""Lire, comparer et changer la version du firmware.

La version ne vit qu'a un seul endroit : components/arrosage_common/include/
version.h. Tout le reste s'y refere -- le tag Git, le nom des fichiers publies,
et la comparaison que fait le maitre pour savoir s'il est a jour.

  python tools/version.py                 affiche la version
  python tools/version.py --bump patch   0.1.0 -> 0.1.1
  python tools/version.py --bump minor   0.1.0 -> 0.2.0
  python tools/version.py --bump major   0.1.0 -> 1.0.0
  python tools/version.py --check         verifie que le tag Git correspond
"""

import re
import subprocess
import sys

import os

RACINE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ENTETE = os.path.join(RACINE, "components", "arrosage_common", "include", "version.h")
MOTIF = re.compile(r'#define\s+ARROSAGE_VERSION\s+"(\d+)\.(\d+)\.(\d+)"')


def lire():
    with open(ENTETE, encoding="utf-8") as f:
        m = MOTIF.search(f.read())
    if not m:
        sys.exit(f"version introuvable dans {ENTETE}")
    return tuple(int(x) for x in m.groups())


def ecrire(v):
    with open(ENTETE, encoding="utf-8") as f:
        texte = f.read()
    texte = MOTIF.sub(f'#define ARROSAGE_VERSION "{v[0]}.{v[1]}.{v[2]}"', texte)
    with open(ENTETE, "w", encoding="utf-8", newline="\n") as f:
        f.write(texte)


def tag_git():
    """Dernier tag de version du depot, ou None."""
    r = subprocess.run(["git", "describe", "--tags", "--abbrev=0", "--match", "v*"],
                       cwd=RACINE, capture_output=True, text=True)
    return r.stdout.strip() if r.returncode == 0 else None


def principal():
    v = lire()
    texte = f"{v[0]}.{v[1]}.{v[2]}"

    if "--check" in sys.argv:
        # Le tag et la version doivent dire la meme chose : sinon un binaire
        # annonce une version que le depot ne connait pas, et le maitre
        # proposera indefiniment la meme mise a jour.
        t = tag_git()
        if t is None:
            print("aucun tag : rien a comparer")
            return 0
        if t != "v" + texte:
            print(f"DESACCORD : version.h = {texte}, dernier tag = {t}")
            return 1
        print(f"coherent : version {texte} = tag {t}")
        return 0

    if "--bump" in sys.argv:
        i = sys.argv.index("--bump")
        quoi = sys.argv[i + 1] if i + 1 < len(sys.argv) else "patch"
        maj, min_, corr = v
        if quoi == "major":
            maj, min_, corr = maj + 1, 0, 0
        elif quoi == "minor":
            min_, corr = min_ + 1, 0
        elif quoi == "patch":
            corr += 1
        else:
            sys.exit("--bump attend major, minor ou patch")
        ecrire((maj, min_, corr))
        print(f"{texte} -> {maj}.{min_}.{corr}")
        return 0

    print(texte)
    return 0


if __name__ == "__main__":
    sys.exit(principal())
