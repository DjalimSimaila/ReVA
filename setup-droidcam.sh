#!/usr/bin/env bash
# Installe le module NixOS droidcam.nix et charge v4l2loopback (/dev/video9).
# Usage : ./setup-droidcam.sh
set -euo pipefail

DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
CONF=/etc/nixos/configuration.nix

sudo cp "$DIR/droidcam.nix" /etc/nixos/droidcam.nix

if ! grep -q 'droidcam.nix' "$CONF"; then
  if grep -q 'imports = \[' "$CONF"; then
    sudo cp "$CONF" "$CONF.bak-droidcam"
    sudo sed -i '0,/imports = \[/s||imports = [ ./droidcam.nix|' "$CONF"
  else
    echo "Pas de 'imports = [' trouvé dans $CONF : ajoute ./droidcam.nix à la main." >&2
    exit 1
  fi
fi

sudo nixos-rebuild switch

# Charge le module tout de suite (évite un reboot)
sudo modprobe -r v4l2loopback 2>/dev/null || true
sudo modprobe v4l2loopback devices=1 video_nr=9 card_label="DroidCam" exclusive_caps=1

ls -l /dev/video9
echo "OK. Lance : nix shell nixpkgs#droidcam -c droidcam-cli <ip> 4747"
