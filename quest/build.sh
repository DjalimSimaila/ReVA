#!/usr/bin/env bash
# Construit l'app Quest, l'installe sur le casque branché en USB, la lance
# et relie les ports 8080/8081 au PC. Windows (MSYS2) et Linux (NixOS compris).
#
#   ./build.sh            configure + build + install + lance
#   ./build.sh build      build seulement (sans reconfigurer : garde la scène)
#   ./build.sh install    install + lance seulement (APK déjà construit)
#   ./build.sh forward    relie seulement les ports (après avoir rebranché le câble)
#
# L'éditeur Unity ne doit pas avoir le projet ouvert pendant le build.
# Variables : UNITY=<chemin de l'éditeur>, ADB=<chemin d'adb>, POSE_PORT=<port local>, SERIAL="<s1> <s2>" (par défaut : tous les casques branchés).
set -e

HERE="$(cd "$(dirname "$0")" && pwd)"
# Les outils Android de Unity refusent les chemins non ASCII (« 5e année »...), et un lien
# symbolique ne suffit pas (Unity le résout). On monte donc quest/ sur un chemin ASCII,
# uniquement pour le processus Unity (bubblewrap, voir plus bas).
ASCII_MOUNT=""
if LC_ALL=C grep -q '[^ -~]' <<<"$HERE"; then
  ASCII_MOUNT="${XDG_CACHE_HOME:-$HOME/.cache}/reva-quest"
  mkdir -p "$ASCII_MOUNT"
  REAL_HERE="$HERE"
  HERE="$ASCII_MOUNT"
fi
PROJECT="$HERE/ReVAQuest"                       # vu par Unity (chemin ASCII)
HOSTPROJECT="${REAL_HERE:-$HERE}/ReVAQuest"      # vu par ce script
APK="$HOSTPROJECT/Builds/ReVA.apk"
PKG=fr.reva.quest
WANTED=$(sed -n 's/^m_EditorVersion: //p' "$HOSTPROJECT/ProjectSettings/ProjectVersion.txt")
RUN=()   # préfixe pour lancer l'éditeur (environnement FHS sous NixOS)

step() { echo; echo "==> $*"; }
die() { echo "$*" >&2; exit 1; }

# Version demandée par le projet si elle est installée, sinon la plus récente de la
# même branche (6000.6.x...), sinon la plus récente tout court.
pick_version() {
  local dir=$1 best
  [ -d "$dir/$WANTED" ] && { echo "$WANTED"; return; }
  best=$(ls "$dir" 2>/dev/null | grep "^${WANTED%.*}\." | sort -V | tail -1)
  [ -z "$best" ] && best=$(ls "$dir" 2>/dev/null | sort -V | tail -1)
  echo "$best"
}

case "$(uname -s)" in
  MINGW*|MSYS*|CYGWIN*)
    HUB_DIR="/c/Program Files/Unity/Hub/Editor"
    VERSION=$(pick_version "$HUB_DIR")
    UNITY_DIR="$HUB_DIR/$VERSION/Editor"
    : "${UNITY:=$UNITY_DIR/Unity.exe}"
    : "${ADB:=$UNITY_DIR/Data/PlaybackEngines/AndroidPlayer/SDK/platform-tools/adb.exe}"
    ;;
  *)
    HUB_DIR="$HOME/Unity/Hub/Editor"
    VERSION=$(pick_version "$HUB_DIR")
    UNITY_DIR="$HUB_DIR/$VERSION/Editor"
    : "${UNITY:=$UNITY_DIR/Unity}"
    : "${ADB:=$(command -v adb || echo "$UNITY_DIR/Data/PlaybackEngines/AndroidPlayer/SDK/platform-tools/adb")}"
    if [ -e /etc/NIXOS ]; then
      # L'éditeur est un binaire Linux générique : il tourne dans l'environnement FHS
      # de Unity Hub (paquet nixpkgs unityhub).
      FHS=""
      if hub=$(command -v unityhub 2>/dev/null); then
        FHS=$(grep -o '/nix/store/[^"]*-unityhub-fhs-env-[^/"]*/bin/unityhub-fhs-env' "$(readlink -f "$hub")" | head -1)
      fi
      [ -z "$FHS" ] && FHS=$(ls -d /nix/store/*-unityhub-fhs-env-*/bin/unityhub-fhs-env 2>/dev/null | sort -V | tail -1)
      [ -x "$FHS" ] || die "NixOS : environnement FHS de Unity Hub introuvable (installer le paquet unityhub)."
      # UnityShaderCompiler a besoin de libtinfo.so.6, absente de l'env FHS : sans elle il ne
      # démarre pas et Unity abandonne sur « Failed to get ipc connection ». On injecte un
      # ncurses 64 bits du store (les ncurses 32 bits donnent « wrong ELF class »).
      NCURSES_LIB=""
      for d in /nix/store/*-ncurses-6*/lib; do
        case "$d" in *musl*|*-dev/*) continue ;; esac
        file -L "$d/libtinfo.so.6" 2>/dev/null | grep -q "64-bit.*x86-64" && NCURSES_LIB=$d
      done
      [ -n "$NCURSES_LIB" ] || echo "Attention : ncurses 64 bits introuvable dans /nix/store (nix-shell -p ncurses), le shader compiler risque d'échouer."
      RUN=(env "LD_LIBRARY_PATH=$NCURSES_LIB" "$FHS")
    fi
    ;;
esac

if [ -n "$ASCII_MOUNT" ]; then
  BWRAP=$(command -v bwrap || ls /nix/store/*-bubblewrap-*/bin/bwrap 2>/dev/null | sort -V | tail -1 || true)
  [ -x "$BWRAP" ] || die "Chemin non ASCII ($REAL_HERE) et bubblewrap (bwrap) introuvable : déplace le projet dans un chemin sans accent."
  RUN=("$BWRAP" --dev-bind / / --bind "$REAL_HERE" "$ASCII_MOUNT" -- "${RUN[@]}")
fi

unity() {
  [ -e "$UNITY" ] || die "Unity introuvable ($UNITY). Installer $WANTED via Unity Hub, ou UNITY=<chemin>."
  [ -d "$UNITY_DIR/Data/PlaybackEngines/AndroidPlayer" ] || [ -n "${UNITY_SKIP_ANDROID_CHECK:-}" ] ||
    die "Unity $VERSION n'a pas le module Android : Unity Hub > Installs > Add modules >
Android Build Support (+ SDK & NDK Tools, OpenJDK)."
  [ "$VERSION" = "$WANTED" ] || echo "(Unity $VERSION au lieu de $WANTED : le projet sera mis à niveau)"
  local log="$HOSTPROJECT/Logs/batch-$1.log"
  mkdir -p "$HOSTPROJECT/Logs"
  "${RUN[@]}" "$UNITY" -batchmode -nographics -projectPath "$PROJECT" -buildTarget Android \
           -executeMethod "ReVAProjectSetup.$1" $2 -logFile "$log" \
    || { echo "Echec Unity ($1), voir $log"; grep -E "error CS|Error|Exception" "$log" | head -20; exit 1; }
}

# Casques branchés (un ou plusieurs). SERIAL="s1 s2" pour n'en viser que certains.
SERIALS=()
check_device() {
  local line serial state
  while read -r serial state; do
    [ "$state" = device ] || continue
    if [ -n "${SERIAL:-}" ]; then case " $SERIAL " in *" $serial "*) ;; *) continue ;; esac; fi
    SERIALS+=("$serial")
  done < <("$ADB" devices | sed 1d)
  if [ ${#SERIALS[@]} -eq 0 ]; then
    echo "Casque non disponible ($("$ADB" devices | sed -n 2p))."
    echo "Branche-le en USB et accepte 'Autoriser le debogage USB' dans le casque."
    exit 1
  fi
  echo "Casque(s) : ${SERIALS[*]}"
}

# Port local de la pose : 8081, sauf s'il est déjà pris sur le PC (ex. LanguageTool).
pose_port() {
  if [ -n "${POSE_PORT:-}" ]; then echo "$POSE_PORT"; return; fi
  if command -v ss >/dev/null && ss -ltn 2>/dev/null | grep -q '[:.]8081 '; then
    "$ADB" forward --list 2>/dev/null | grep -q 'tcp:8081 tcp:8081' && { echo 8081; return; }
    echo 18081
  else
    echo 8081
  fi
}

# Casque n° i (0 = premier) : caméra sur 8080+2i, pose sur <port de pose>+2i, pour que
# plusieurs casques cohabitent sur le même PC (un joueur par casque en mode duel).
forward() {
  local base i=0 serial cam pose exe
  base=$(pose_port)
  case "$(uname -s)" in
    MINGW*|MSYS*|CYGWIN*) exe="cd build-win && ./CoursOpenCv.exe" ;;
    *) exe="cd build && ./CoursOpenCv" ;;
  esac
  for serial in "${SERIALS[@]}"; do
    cam=$((8080 + 2 * i)); pose=$((base + 2 * i))
    "$ADB" -s "$serial" forward "tcp:$cam" tcp:8080 >/dev/null
    "$ADB" -s "$serial" forward "tcp:$pose" tcp:8081 >/dev/null
    echo "Casque $((i + 1)) ($serial) : camera http://127.0.0.1:$cam/  |  pose 127.0.0.1:$pose"
    echo "  $exe${SERIALS[1]:+ --duel $((i + 1))} http://127.0.0.1:$cam/ auto <map.json> --casque 127.0.0.1:$pose"
    i=$((i + 1))
  done
  [ "$base" = 8081 ] || echo "(8081 est deja pris sur ce PC : la pose part de $base)"
  echo
  echo "Mets le(s) casque(s), puis lance les commandes ci-dessus cote PC (une par joueur)."
}

case "${1:-all}" in
  all|build)
    [ "${1:-all}" = all ] && { step "Configuration du projet Unity"; unity Configure -quit; }
    step "Build de l'APK (quelques minutes)"; unity Build
    [ -f "$APK" ] || die "APK absent apres le build : voir $HOSTPROJECT/Logs/batch-Build.log"
    ;&
  install)
    check_device
    step "Installation sur le casque"; for d in "${SERIALS[@]}"; do echo "- $d"; "$ADB" -s "$d" install -r -g "$APK"; done
    step "Lancement"; for d in "${SERIALS[@]}"; do "$ADB" -s "$d" shell am start -n "$PKG/com.unity3d.player.UnityPlayerGameActivity" >/dev/null; done
    ;&
  forward)
    [ ${#SERIALS[@]} -gt 0 ] || check_device
    step "Redirection des ports"; forward
    ;;
  *) sed -n 2,11p "$0"; exit 1 ;;
esac
