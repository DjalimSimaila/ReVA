#!/usr/bin/env bash
# Construit l'app Quest, l'installe sur le casque branché en USB, la lance
# et relie les ports 8080/8081 au PC.
#
#   ./build.sh            configure + build + install + lance
#   ./build.sh install    install + lance seulement (APK déjà construit)
#   ./build.sh forward    relie seulement les ports (après avoir rebranché le câble)
#
# L'éditeur Unity ne doit pas avoir le projet ouvert pendant le build.
set -e

UNITY_VERSION=6000.6.6f1
UNITY_DIR="/c/Program Files/Unity/Hub/Editor/$UNITY_VERSION/Editor"
UNITY="$UNITY_DIR/Unity.exe"
ADB="$UNITY_DIR/Data/PlaybackEngines/AndroidPlayer/SDK/platform-tools/adb.exe"
HERE="$(cd "$(dirname "$0")" && pwd)"
PROJECT="$HERE/ReVAQuest"
APK="$PROJECT/Builds/ReVA.apk"
PKG=fr.reva.quest

step() { echo; echo "==> $*"; }

unity() {
  local log="$PROJECT/Logs/batch-$1.log"
  "$UNITY" -batchmode -nographics -projectPath "$PROJECT" -buildTarget Android \
           -executeMethod "ReVAProjectSetup.$1" $2 -logFile "$log" \
    || { echo "Echec Unity ($1), voir $log"; grep -E "error CS|Error" "$log" | head -20; exit 1; }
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

forward() {
  "$ADB" forward tcp:8080 tcp:8080 >/dev/null
  "$ADB" forward tcp:8081 tcp:8081 >/dev/null
  echo "Ports relies : camera http://127.0.0.1:8080/  |  pose 127.0.0.1:8081"
}

case "${1:-all}" in
  all)
    step "Configuration du projet Unity"; unity Configure -quit
    step "Build de l'APK (quelques minutes)"; unity Build
    ;&
  install)
    check_device
    step "Installation sur le casque"; "$ADB" install -r -g "$APK"
    step "Lancement"; "$ADB" shell am start -n "$PKG/com.unity3d.player.UnityPlayerGameActivity" >/dev/null
    ;&
  forward)
    check_device
    step "Redirection des ports"; forward
    echo
    echo "Mets le casque, puis cote PC :"
    echo "  cd build-win && ./CoursOpenCv.exe http://127.0.0.1:8080/ auto --casque 127.0.0.1"
    ;;
  *) sed -n 2,9p "$0"; exit 1 ;;
esac
