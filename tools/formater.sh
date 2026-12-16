#!/bin/sh
# Applique le style du depot a toutes les sources C suivies par git.
#
# La liste vient de git, comme dans tools/verifier_style.py : formater et
# verifier doivent porter exactement sur les memes fichiers, sinon le controle
# signale un fichier que la mise en forme ne corrige jamais.
#
#   ./tools/formater.sh
set -e

RACINE=$(cd "$(dirname "$0")/.." && pwd)
cd "$RACINE"

OUTIL=""
for f in E:/Espressif/python_env/*/Scripts/clang-format.exe \
         E:/Espressif/python_env/*/Scripts/clang-format; do
    [ -x "$f" ] && OUTIL="$f" && break
done
if [ -z "$OUTIL" ]; then
    OUTIL=$(command -v clang-format || true)
fi
if [ -z "$OUTIL" ]; then
    echo "clang-format introuvable : <python de l env ESP-IDF> -m pip install clang-format" >&2
    exit 2
fi

FICHIERS=$(git ls-files '*.c' '*.h' | grep -v '^tests/host/stubs/' || true)
[ -z "$FICHIERS" ] && { echo "aucune source a formater" >&2; exit 2; }

# shellcheck disable=SC2086
"$OUTIL" --style=file -i $FICHIERS
echo "formatage applique : $(echo "$FICHIERS" | wc -l | tr -d ' ') fichiers"
