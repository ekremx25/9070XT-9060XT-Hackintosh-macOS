<div align="center">

# RDNA4 driver for macOS

**AMD Radeon RX 9070 · RX 9070 XT · RX 9060 XT on macOS Tahoe (Hackintosh / OpenCore)**

Kernel driver · Display · Metal · Video decode & encode · One-click installer

[![Latest release](https://img.shields.io/github/v/release/ekremx25/9070XT-9060XT-Hackintosh-macOS?style=flat-square&label=release)](https://github.com/ekremx25/9070XT-9060XT-Hackintosh-macOS/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/ekremx25/9070XT-9060XT-Hackintosh-macOS/total?style=flat-square)](https://github.com/ekremx25/9070XT-9060XT-Hackintosh-macOS/releases)
[![CI](https://img.shields.io/github/actions/workflow/status/ekremx25/9070XT-9060XT-Hackintosh-macOS/ci.yml?branch=main&style=flat-square&label=CI)](https://github.com/ekremx25/9070XT-9060XT-Hackintosh-macOS/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue?style=flat-square)](LICENSE)
![macOS 26 Tahoe](https://img.shields.io/badge/macOS-26%20Tahoe-black?style=flat-square&logo=apple)

**English** · [Türkçe](README.tr.md) · [中文](README.zh-CN.md)

</div>

![League of Legends on an RX 9070 XT under macOS Tahoe 26.7.3 (4K, 196 FPS)](docs/images/lol-rx9070xt.jpg)
<p align="center"><em>League of Legends on an RX 9070 XT, macOS Tahoe 26.7.3, 4K: 196 FPS (rc7m, Metal 285).</em></p>

## Overview

An open driver stack that runs the macOS 26 (Tahoe) desktop on an AMD RDNA4 graphics card in an OpenCore PC.

| Card | Status |
|---|---|
| RX 9070 / RX 9070 XT (Navi 48) | **Supported**: proven on the developer's machine |
| RX 9060 XT (Navi 44) | **Experimental**: desktop, Metal and two monitors work on a tester's card; see [Known issues](docs/KNOWN_ISSUES.md) |

> [!IMPORTANT]
> **Back up your EFI folder to a USB stick before you install.** The installer edits your OpenCore `config.plist`.
> It keeps a backup and adds a boot-menu entry that restores it, but a copy of your own is the safest way back.
> Read `READ FIRST.txt` in the DMG first. Use at your own risk.

> [!NOTE]
> **macOS 27.2 (Golden Gate, NullMoth Liberator):** the driver for the RX 9070 / 9070 XT on macOS 27 (package 0.1.4, built
> from this repository's 0.1.3 source) has its own repository:
> [9070XT-Hackintosh-macOS27](https://github.com/ekremx25/9070XT-Hackintosh-macOS27).

## Requirements

- An OpenCore PC with an AMD Radeon RX 9070, RX 9070 XT or RX 9060 XT
- macOS 26 Tahoe (macOS 27: see the note above)
- A backup of your EFI folder on a USB stick
- An administrator account (the installer asks for your password once)

Everything the installer changes, and how to undo it: [docs/INSTALL.md](docs/INSTALL.md).

## Install

1. Download `RDNA4-macOS-<version>.dmg` from [Releases](https://github.com/ekremx25/9070XT-9060XT-Hackintosh-macOS/releases/latest)
   and check it against `SHA256SUMS.txt`.
2. Read `READ FIRST.txt` in the DMG and back up your EFI folder.
3. Open **RDNA4 Install** (first time: right-click → Open) and follow the steps.
4. Restart. **After the first boot, wait about 3 minutes before you open apps** (details in
   [docs/INSTALL.md](docs/INSTALL.md#good-to-know-before-you-start)).

Prefer to do it by hand? Every step is written out in
[installer/README-INSTALL.md → Manual install](installer/README-INSTALL.md#manual-install-for-experts).

## What works

Proven on an RX 9070 XT with macOS Tahoe 26.7.

| Area | State |
|---|---|
| Desktop | WindowServer on the card (Metal), AMFI and SIP left on (each Mac signs its own Metal bundle) |
| Displays | DisplayPort 4K at 160 Hz + a second monitor at 165 Hz; modes and rates from the monitor's EDID; HDMI 2.0 up to 165 Hz |
| Hot-plug | Second monitor plugged, unplugged or moved while running, also while a video plays |
| Metal | Metal for applications; OpenGL through Apple's GL-on-Metal renderer |
| WebGL | Google Maps (vector map) in Edge: 3D textures and their mipmaps, MSAA, integer vertex attributes |
| Scaled HiDPI | 4K in a scaled mode (e.g. 3008×1692): only finished frames reach the screen, no flickering glass sidebars |
| Video decode | H.264, HEVC (Main / Main10) and VP9 on the card's VCN in Edge, Brave, Firefox, VLC and QuickTime; AV1 (8/10-bit, up to 4096×2304) in Safari and Edge. See [AV1 hardware decoding](docs/SETTINGS.md#av1-hardware-decoding-youtube-safari-edge) |
| Video encode | H.264 and HEVC hardware encoders through VideoToolbox (OBS, ffmpeg `*_videotoolbox`) |
| Fans | The card's own curve by default; Quiet / Cool presets, "fans always on" and a custom five-point curve in RDNA4 Settings |
| Temperatures | Hot spot and fan always; edge / memory / power when the video engine is idle; SMC keys for iStat Menus through `tools/smcnavi48gpu` |

Something not working? Check [Known issues](docs/KNOWN_ISSUES.md) first.

## Documentation

| Document | Read it when |
|---|---|
| [Install and first start](docs/INSTALL.md) | Before you install: what the installer changes, the first boot, busy boost |
| [Settings guide](docs/SETTINGS.md) | HDR, 10-bit, colours, rotation, VRR, fans, Safari, AV1, switching back to older behaviour |
| [Known issues](docs/KNOWN_ISSUES.md) | Something does not work |
| [Changelog](CHANGELOG.md) | What each release changed |
| [Repository layout and building](docs/BUILDING.md) | Developers: folders, licences, how to build and test |
| [How releases are made and checked](docs/RELEASE.md) | What is in the DMG and how to verify it against this source |
| [Contributing](CONTRIBUTING.md) | Reporting a problem, testing a new card, sending a change |
| [Security](SECURITY.md) | What the install changes in macOS security, reporting a vulnerability |

## Reporting a problem

Open an [issue](https://github.com/ekremx25/9070XT-9060XT-Hackintosh-macOS/issues/new/choose) and attach the zip from
**RDNA4 Report** (it contains no serial numbers, user names or other logs). See [CONTRIBUTING.md](CONTRIBUTING.md).

## Credits

This work stands on: the Navi48 / Cobalt64 bring-up bases, RDNA4FB (Sunneva N. Mariu), Mesa RADV, metal2vulkan
(Anees Iqbal) with NullMoth Systems' changes, AMD's open Linux amdgpu driver and firmware, Lilu, OpenCore and AMFIAnchor
(acidanthera, b00t0x), and rcodesign (Gregory Szorc).

AV1 / VP9 hardware decoding: the AV1 parser, the VideoToolbox plug-in structure (AV1 and VP9) and the YouTube user script are
based on [wh0ami7/vcn-video-decoders](https://github.com/wh0ami7/vcn-video-decoders) by **DrogaBox** and **Izzy** (MIT).

Special thanks to **Roigo** and **moka6483** for testing and help.

## License

This project's own code is released under the [MIT License](LICENSE). Components from other projects keep their own licences
(LGPL-3.0-or-later, BSD-3-Clause, MIT, AMD's redistributable firmware licence and others): see [THIRD-PARTY.md](THIRD-PARTY.md)
and [LICENSES/](LICENSES/). No Apple software is included in this repository.

## Support the project

If this project helps you, a small donation would mean a lot: I'd like to buy a plane ticket to spend New Year's with my family.
Thank you! 🙂

- **PayPal:** [$5](https://paypal.me/EdenEko/5USD) · [$10](https://paypal.me/EdenEko/10USD) · [$15](https://paypal.me/EdenEko/15USD) · [$20](https://paypal.me/EdenEko/20USD) · [any amount](https://paypal.me/EdenEko)
- **USDT (TRC20 / Tron):** `TNgv4mS487ehi96rg5TF5Lgij9fbtASXMM`
  (send on the TRC20 network only; funds sent on another network can be lost)
