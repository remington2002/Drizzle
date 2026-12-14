#!/usr/bin/env python3
"""Decoupe le catalogue en index consultables et fiches individuelles.

Pourquoi ce decoupage
---------------------
Le maitre a 216 Ko de RAM libre. Charger le catalogue entier tient a 40
especes (17,5 Ko mesures) et devient impossible des quelques centaines :
10 000 especes demanderaient 4,2 Mo. Un catalogue de kit vendu doit pouvoir
grossir sans que le materiel change, donc le firmware ne doit JAMAIS tenir le
catalogue entier.

Il ne telecharge donc qu'un morceau d'index (une lettre) pour chercher, puis
la fiche de l'espece choisie -- laquelle finit en NVS avec le pot, ce qui rend
le pot autonome ensuite.

Sortie
------
    catalogue/index/a.txt ... z.txt   lignes "id|cle|libelle"
    catalogue/especes/<id>.json       fiche complete

L'index est du texte a plat, pas du JSON : il se lit au strchr sans allouer
d'arbre, et il reste petit. Une ligne fait une trentaine d'octets.
"""

import argparse
import io
import json
import os
import sys
import unicodedata


def lettre_index(nom: str) -> str:
    """Premiere lettre de recherche : sans accent, sans casse, sans ponctuation."""
    if not nom:
        return "_"
    decompose = unicodedata.normalize("NFD", nom.strip().lower())
    base = "".join(c for c in decompose if unicodedata.category(c) != "Mn")
    for c in base:
        if "a" <= c <= "z":
            return c
    return "_"  # chiffres, symboles : une case a part, jamais perdue


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("source", nargs="?", default="catalogue/especes.json")
    ap.add_argument("--sortie", default="catalogue")
    args = ap.parse_args()

    with io.open(args.source, encoding="utf-8") as f:
        doc = json.load(f)

    especes = doc.get("especes", [])
    if not especes:
        print("catalogue vide", file=sys.stderr)
        return 1

    # Un id entier, unique et stable : c'est la seule chose que le pot garde
    # avec ses seuils. Les noms peuvent changer, pas les id.
    ids = set()
    for e in especes:
        i = e.get("id")
        if not isinstance(i, int) or not (0 <= i <= 0xFFFF):
            print(f"id invalide : {i!r}", file=sys.stderr)
            return 1
        if i in ids:
            print(f"id en double : {i}", file=sys.stderr)
            return 1
        ids.add(i)
        if not e.get("nom"):
            print(f"espece {i} sans cle 'nom'", file=sys.stderr)
            return 1

    dossier_index = os.path.join(args.sortie, "index")
    dossier_fiches = os.path.join(args.sortie, "especes")
    os.makedirs(dossier_index, exist_ok=True)
    os.makedirs(dossier_fiches, exist_ok=True)

    # On repart propre : un shard oublie ferait reapparaitre une espece
    # supprimee du catalogue, sans que rien ne le signale.
    for f in os.listdir(dossier_index):
        if f.endswith(".txt"):
            os.remove(os.path.join(dossier_index, f))
    for f in os.listdir(dossier_fiches):
        if f.endswith(".json"):
            os.remove(os.path.join(dossier_fiches, f))

    shards = {}
    for e in especes:
        cle = e["nom"]
        libelle = e.get("libelle") or cle
        # Le pipe est le separateur : on refuse une valeur qui en contient,
        # sinon une ligne se relirait de travers.
        for champ in (cle, libelle):
            if "|" in champ or "\n" in champ:
                print(f"caractere interdit dans {cle!r}", file=sys.stderr)
                return 1
        shards.setdefault(lettre_index(cle), []).append((e["id"], cle, libelle))

        with io.open(os.path.join(dossier_fiches, f"{e['id']}.json"), "w",
                     encoding="utf-8", newline="\n") as f:
            # ensure_ascii=False : les accents restent lisibles dans le depot.
            json.dump(e, f, ensure_ascii=False, indent=1, sort_keys=True)
            f.write("\n")

    total_index = 0
    plus_gros = None
    for lettre, lignes in sorted(shards.items()):
        lignes.sort(key=lambda t: t[1])
        chemin = os.path.join(dossier_index, f"{lettre}.txt")
        with io.open(chemin, "w", encoding="utf-8", newline="\n") as f:
            for i, cle, libelle in lignes:
                f.write(f"{i}|{cle}|{libelle}\n")
        taille = os.path.getsize(chemin)
        total_index += taille
        if plus_gros is None or taille > plus_gros[1]:
            plus_gros = (lettre, taille)

    # Un fichier d'information minuscule : le maitre n'a pas besoin de
    # telecharger l'index pour afficher « v4 · 41 especes ».
    info = {"version": doc.get("version", 0), "total": len(especes)}
    with io.open(os.path.join(args.sortie, "info.json"), "w",
                 encoding="utf-8", newline="\n") as f:
        json.dump(info, f, ensure_ascii=False)
        f.write("\n")

    print(f"{len(especes)} especes")
    print(f"index : {len(shards)} shard(s), {total_index} octets au total")
    if plus_gros:
        lettre, taille = plus_gros
        # C'est ce chiffre qui decide si le maitre tient : il ne charge qu'un
        # shard a la fois.
        print(f"plus gros shard : {lettre!r} = {taille} octets")
    print(f"fiches : {len(especes)} fichiers dans {dossier_fiches}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
