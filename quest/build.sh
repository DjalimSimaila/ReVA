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
# Variables : UNITY=<chemin de l'éditeur>, ADB=<chemin d'adb>, POSE_PORT=<port local>.
set -e

HERE="$(cd "$(dirname "$0")" && pwd)"
PROJECT="$HERE/ReVAQuest"
APK="$PROJECT/Builds/ReVA.apk"
PKG=fr.reva.quest
WANTED=$(sed -n 's/^m_EditorVersion: //p' "$PROJECT/ProjectSettings/ProjectVersion.txt")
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
      RUN=(env -u LD_LIBRARY_PATH "$FHS")
    fi
    ;;
esac

unity() {
  [ -e "$UNITY" ] || die "Unity introuvable ($UNITY). Installer $WANTED via Unity Hub, ou UNITY=<chemin>."
  [ -d "$UNITY_DIR/Data/PlaybackEngines/AndroidPlayer" ] || [ -n "${UNITY_SKIP_ANDROID_CHECK:-}" ] ||
    die "Unity $VERSION n'a pas le module Android : Unity Hub > Installs > Add modules >
Android Build Support (+ SDK & NDK Tools, OpenJDK)."
  [ "$VERSION" = "$WANTED" ] || echo "(Unity $VERSION au lieu de $WANTED : le projet sera mis à niveau)"
  local log="$PROJECT/Logs/batch-$1.log"
  mkdir -p "$PROJECT/Logs"
  "${RUN[@]}" "$UNITY" -batchmode -nographics -projectPath "$PROJECT" -buildTarget Android \
           -executeMethod "ReVAProjectSetup.$1" $2 -logFile "$log" \
    || { echo "Echec Unity ($1), voir $log"; grep -E "error CS|Error|Exception" "$log" | head -20; exit 1; }
}

check_device() {
  local state
  state=$("$ADB" get-state 2>/dev/null || true)
  if [ "$state" != "device" ]; then
    echo "Casque non disponible ($("$ADB" devices | sed -n 2p))."
    echo "Branche-le en USB et accepte 'Autoriser le debogage USB' dans le casque."
    exit 1
  fi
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

forward() {
  local port
  port=$(pose_port)
  "$ADB" forward tcp:8080 tcp:8080 >/dev/null
  "$ADB" forward "tcp:$port" tcp:8081 >/dev/null
  echo "Ports relies : camera http://127.0.0.1:8080/  |  pose 127.0.0.1:$port"
  [ "$port" = 8081 ] || echo "(8081 est deja pris sur ce PC : la pose passe par $port)"
  echo
  echo "Mets le casque, puis cote PC :"
  case "$(uname -s)" in
    MINGW*|MSYS*|CYGWIN*) echo "  cd build-win && ./CoursOpenCv.exe http://127.0.0.1:8080/ auto --casque 127.0.0.1:$port" ;;
    *) echo "  cd build && ./CoursOpenCv http://127.0.0.1:8080/ auto --casque 127.0.0.1:$port" ;;
  esac
}

case "${1:-all}" in
  all|build)
    [ "${1:-all}" = all ] && { step "Configuration du projet Unity"; unity Configure -quit; }
    step "Build de l'APK (quelques minutes)"; unity Build
    [ -f "$APK" ] || die "APK absent apres le build : voir $PROJECT/Logs/batch-Build.log"
    ;&
  install)
    check_device
    step "Installation sur le casque"; "$ADB" install -r -g "$APK"
    step "Lancement"; "$ADB" shell am start -n "$PKG/com.unity3d.player.UnityPlayerGameActivity" >/dev/null
    ;&
  forward)
    check_device
    step "Redirection des ports"; forward
    ;;
  *) sed -n 2,11p "$0"; exit 1 ;;
esac
