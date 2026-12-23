MONITOR SOUND (optional, off by default)

What it does
  A monitor becomes a sound output in macOS (48 kHz, stereo): its speakers, or headphones plugged into it.

What it needs
  - RX 9070 or RX 9070 XT with RDNA4 0.10.7 or later installed
  - one of these:
      the SECOND monitor on DisplayPort, if it reports that it takes sound
      the HDMI monitor of a three-display setup (two on DisplayPort, one on HDMI, all plugged in at start)
  One monitor at a time. With three displays the HDMI monitor comes first.

Tested on one Mac: RX 9070 XT, headphones on a DisplayPort monitor, and a Samsung HDMI monitor.
RX 9060 XT: experimental, not tried yet.
Not supported: the main monitor, a single monitor, HDMI with two displays, surround sound.

Turn it on (copy this folder to your Desktop first)
  zsh ~/Desktop/"Monitor Sound (optional)"/monitor-sound.sh on
  If macOS asks: System Settings > Privacy & Security > Allow. Then restart.
  Choose the monitor in System Settings > Sound.
  "HDMI Sound" from 0.10.6 already on: run this once more to update it.

Turn it off
  zsh ~/Desktop/"Monitor Sound (optional)"/monitor-sound.sh off
  Then restart. RDNA4 Uninstall does not remove this part, so turn it off first.
