# Module NixOS : webcam virtuelle pour DroidCam (v4l2loopback)
# Utilisation : ajouter `./droidcam.nix` dans `imports = [ ... ];`
# de /etc/nixos/configuration.nix, puis `sudo nixos-rebuild switch`.
{ config, pkgs, ... }:
{
  boot.extraModulePackages = [ config.boot.kernelPackages.v4l2loopback ];
  boot.kernelModules = [ "v4l2loopback" ];
  boot.extraModprobeConfig = ''
    options v4l2loopback devices=1 video_nr=9 card_label="DroidCam" exclusive_caps=1
  '';
}
