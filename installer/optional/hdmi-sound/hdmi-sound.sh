#!/bin/zsh
# Sound over HDMI for the third display (optional, off by default). RX 9070 / 9070 XT, RDNA4 0.10.6 or newer.
#   zsh hdmi-sound.sh on       installs Navi48Audio.kext and lights the HDMI monitor in HDMI mode from the next start
#   zsh hdmi-sound.sh off      takes both back
#   zsh hdmi-sound.sh status   shows the state, changes nothing
set -eu
here=${0:A:h}; new=$here/Navi48Audio.kext; k=/Library/Extensions/Navi48Audio.kext
case ${1:-status} in
on)
  [[ -d $new ]] || { echo "Navi48Audio.kext is not next to this script. Nothing was changed."; exit 1 }
  codesign --verify --strict "$new" || { echo "Navi48Audio.kext is damaged. Nothing was changed."; exit 1 }
  echo "Administrator password:"; sudo -v
  sudo rm -rf $k; sudo ditto --noextattr --noqtn "$new" $k; sudo chown -R root:wheel $k; sudo chmod -R go-w $k
  sudo kmutil load -p $k 2>/dev/null || echo "macOS asks for permission: System Settings > Privacy & Security > Allow."
  sudo nvram navi48-hdmi3audio=1
  echo "ON. Restart, then choose the HDMI monitor in System Settings > Sound." ;;
off)
  echo "Administrator password:"; sudo -v
  sudo rm -rf $k; sudo nvram -d navi48-hdmi3audio 2>/dev/null || true
  echo "OFF. Restart to finish." ;;
status)
  if [[ -d $k ]]; then echo "Navi48Audio.kext: $(plutil -extract CFBundleVersion raw $k/Contents/Info.plist)"; else echo "Navi48Audio.kext: not installed"; fi
  nvram navi48-hdmi3audio 2>/dev/null || echo "navi48-hdmi3audio: not set" ;;
*) echo "usage: zsh hdmi-sound.sh on | off | status"; exit 2 ;;
esac
