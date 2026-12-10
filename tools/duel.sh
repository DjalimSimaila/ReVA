#!/usr/bin/env bash
# Lance les deux instances d'un duel (une fenêtre par joueur) depuis build/.
#
#   tools/duel.sh "<args joueur 1>" "<args joueur 2>"
#
# Chaque joueur a ses propres arguments (caméra ou IA, calibration, casque) : voir le README.
# Exemples (depuis la racine du dépôt, après `nix develop`) :
#   IA contre IA :
#     tools/duel.sh "--ia-modele modele_rl --spectateur ../assets/maps/demo.json" \
#                   "--ia-modele modele --spectateur ../assets/maps/demo.json"
#   Humain (webcam 0) contre IA :
#     tools/duel.sh "0 ../camera.yaml ../assets/maps/demo.json" \
#                   "--ia-modele modele_rl --spectateur ../assets/maps/demo.json"
#   Deux webcams :
#     tools/duel.sh "0 ../cam0.yaml ../assets/maps/demo.json" "1 ../cam1.yaml ../assets/maps/demo.json"
# Ctrl+C arrête les deux. Les chemins sont relatifs à build/ et ne doivent pas contenir d'espace.
set -euo pipefail
if [ $# -ne 2 ]; then
  sed -n '2,/^set -/p' "$0" | sed '$d' | sed 's/^# \{0,1\}//'
  exit 2
fi
cd "$(dirname "$0")/../build"
./CoursOpenCv --duel 1 $1 &
pid1=$!
sleep 1
./CoursOpenCv --duel 2 $2 &
pid2=$!
trap 'kill $pid1 $pid2 2>/dev/null || true' INT TERM EXIT
wait $pid1 $pid2
