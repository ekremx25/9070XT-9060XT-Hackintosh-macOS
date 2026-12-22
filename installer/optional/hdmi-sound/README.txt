HDMI SOUND (optional, off by default)

What it does
  The HDMI monitor of a three-display setup becomes a sound output in macOS: 48 kHz, stereo.

What it needs
  - RX 9070 or RX 9070 XT with RDNA4 0.10.6 installed
  - two monitors on DisplayPort and one on HDMI, all plugged in at start
  - an HDMI monitor or TV that takes sound

Tested on one Mac: RX 9070 XT with a Samsung HDMI monitor.
RX 9060 XT: experimental, not tried yet.
Not supported: sound over DisplayPort, HDMI with one or two displays, surround sound.

Turn it on (copy this folder to your Desktop first)
  zsh ~/Desktop/"HDMI Sound (optional)"/hdmi-sound.sh on
  If macOS asks: System Settings > Privacy & Security > Allow. Then restart.
  Choose the monitor in System Settings > Sound.

Turn it off
  zsh ~/Desktop/"HDMI Sound (optional)"/hdmi-sound.sh off
  Then restart. RDNA4 Uninstall does not remove this part, so turn it off first.
