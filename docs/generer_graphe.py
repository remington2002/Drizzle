#!/usr/bin/env python3
"""Injecte un CSV de mesures dans graphe-sechage.html.

Usage :
    python generer_graphe.py mesures/sechage-2026-12-13.csv

Le fichier HTML de sortie contient les donnees en dur : il s'ouvre par double
clic, sans serveur ni fetch. Regenerer le HTML apres chaque capture.
"""
import csv
import json
import sys
from datetime import datetime
from pathlib import Path

RACINE = Path(__file__).resolve().parent
MODELE = RACINE / "graphe-sechage.modele.html"
SORTIE = RACINE / "graphe-sechage.html"


def charger(chemin_csv: Path):
    """Lit le CSV et renvoie une liste de points normalises."""
    points = []
    with chemin_csv.open(encoding="utf-8-sig") as f:
        lecteur = csv.DictReader(f, delimiter=";")
        for ligne in lecteur:
            try:
                horodatage = datetime.strptime(ligne["horodatage"], "%Y-%m-%d %H:%M:%S")
                brut = int(ligne["brut"])
                pct = int(ligne["pct"])
                lisse = int(ligne["brut_lisse"]) if ligne.get("brut_lisse") else None
                pct_l = int(ligne["pct_lisse"]) if ligne.get("pct_lisse") else None
            except (KeyError, ValueError):
                continue
            points.append({"h": horodatage, "brut": brut, "pct": pct,
                           "lisse": lisse, "pct_l": pct_l})

    if not points:
        return []

    debut = points[0]["h"]
    return [
        {
            "t": int((p["h"] - debut).total_seconds()),
            "brut": p["brut"],
            "pct": p["pct"],
            "lisse": p["lisse"],
            "pct_l": p["pct_l"],
        }
        for p in points
    ]


def main():
    if len(sys.argv) < 2:
        print("usage: python generer_graphe.py <fichier.csv>", file=sys.stderr)
        return 1

    chemin = Path(sys.argv[1])
    if not chemin.exists():
        print(f"introuvable : {chemin}", file=sys.stderr)
        return 1

    points = charger(chemin)
    if not points:
        print("aucune mesure exploitable dans le CSV", file=sys.stderr)
        return 1

    # Sous-echantillonnage : un point toutes les 6 mesures suffit a l'oeil et
    # garde le HTML leger meme apres des heures de capture.
    if len(points) > 600:
        pas = len(points) // 600 + 1
        points = points[::pas] + [points[-1]]

    html = MODELE.read_text(encoding="utf-8")
    bloc = f"window.DONNEES = {json.dumps(points, separators=(',', ':'))};"

    # Remplace le bloc DONNEES par les vraies valeurs
    ancre = "const DONNEES = window.DONNEES"
    if ancre in html:
        debut = html.index(ancre)
        fin = html.index("];", debut) + 2
        html = html[:debut] + bloc + "\n" + html[fin:]
    else:
        print(f"ancre '{ancre}' introuvable dans {MODELE}", file=sys.stderr)
        print(f"le modele contient-il 'DONNEES' ? {'DONNEES' in html}", file=sys.stderr)
        return 1

    SORTIE.write_text(html, encoding="utf-8")

    duree = points[-1]["t"] / 60
    print(f"{len(points)} points injectes, duree {duree:.0f} min")
    print(f"humidite : {points[0]['pct']}% -> {points[-1]['pct']}%")
    print(f"ecrit : {SORTIE}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
