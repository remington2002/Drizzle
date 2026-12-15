"""Controle de la page servie par le maitre.

Trois verifications que le compilateur ne fait pas et que l'oeil rate :

1. Chaque `getElementById('x')` designe un id qui existe dans la page. Sinon
   l'appel renvoie null et la fonction echoue a l'execution -- sans message,
   puisque l'erreur survient justement dans le code cense afficher les messages.
   (C'est arrive : une fonction `erreur()` ecrivait dans `#err`, absent.)

2. Chaque handler ecrit en attribut (`onclick="nomDeFonction("`) designe une
   fonction reellement definie. Un renommage partiel laisse un bouton mort.

3. Le script s'analyse. Une seule apostrophe non echappee empechait le
   navigateur de definir TOUTES les fonctions de la page : le fichier charge,
   aucune fonction n'existe, et l'interface est muette.

Appelé par tools/publier_release.py : une page cassee ne se publie pas.
"""

import io
import json
import os
import re
import shutil
import subprocess
import sys

RACINE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PAGE = os.path.join(RACINE, "master", "main", "index.html")
SCRIPT = os.path.join(RACINE, "master", "main", "app.js")


def lire(chemin):
    with io.open(chemin, encoding="utf-8") as f:
        return f.read()


def main():
    erreurs = []
    page = lire(PAGE)
    script = lire(SCRIPT)

    # 1. ids
    ids = set(re.findall(r'id="([^"]+)"', page))
    utilises = set(re.findall(r"getElementById\('([^']+)'\)", page + script))
    manquants = sorted(utilises - ids)
    for nom in manquants:
        erreurs.append(f"index.html n'a pas d'element id=\"{nom}\" "
                       f"alors que le script l'utilise")

    # 2. handlers inline
    handlers = set(re.findall(r'on(?:click|change|input)="([A-Za-z_]\w*)\s*\(', page))
    definies = set(re.findall(r'(?:function\s+([A-Za-z_]\w*)|(?:const|let|var)\s+([A-Za-z_]\w*)\s*=\s*(?:async\s*)?\()', page + script))
    definies = {n for groupe in definies for n in groupe if n}
    # Les fonctions affectees sous forme de fleches sont aussi valides.
    definies |= set(re.findall(r'(?:const|let|var)\s+([A-Za-z_]\w*)\s*=', page + script))
    for nom in sorted(handlers - definies):
        erreurs.append(f"bouton onclick=\"{nom}()\" : fonction introuvable")

    # 3. syntaxe du script
    node = shutil.which("node")
    if node is None:
        erreurs.append("node introuvable : le script de la page ne peut pas etre verifie")
    else:
        # Fichier temporaire hors de l'arbre source (un -e geant depasserait la
        # limite de ligne de commande Windows, et un fichier laisse dans
        # master/main se ferait ramasser par un git add -A).
        import tempfile
        essai = os.path.join(tempfile.gettempdir(), "drizzle_verif_page.mjs")
        try:
            with io.open(essai, "w", encoding="utf-8") as f:
                f.write(script)
            # Extension .mjs volontairement : en mode module, une fonction
            # declaree deux fois est une ERREUR. En script classique elle est
            # silencieusement remplacee -- c'est comme ca que deux `duree()`
            # differentes ont coexiste, la seconde masquant la premiere.
            r = subprocess.run([node, "--check", essai], capture_output=True,
                               encoding="utf-8", errors="replace")
            if r.returncode != 0:
                detail = [l for l in (r.stderr or r.stdout).splitlines() if l.strip()]
                erreurs.append("script invalide : " + (detail[1] if len(detail) > 1 else "erreur de syntaxe"))
        finally:
            if os.path.exists(essai):
                os.remove(essai)

    if erreurs:
        print("PAGE INVALIDE")
        for e in erreurs:
            print("  -", e)
        return 1

    print(f"page valide : {len(ids)} ids, {len(utilises)} references, "
          f"{len(handlers)} handlers, script analyse")
    return 0


if __name__ == "__main__":
    sys.exit(main())
