<div align="center">

# RDNA4 driver for macOS

**AMD Radeon RX 9070 · RX 9070 XT · RX 9060 XT on macOS Tahoe (Hackintosh / OpenCore)**

Kernel driver · Display · Metal · Video decode & encode · One-click installer

[![Latest release](https://img.shields.io/github/v/release/ekremx25/9070XT-9060XT-Hackintosh-macOS?style=flat-square&label=release)](https://github.com/ekremx25/9070XT-9060XT-Hackintosh-macOS/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/ekremx25/9070XT-9060XT-Hackintosh-macOS/total?style=flat-square)](https://github.com/ekremx25/9070XT-9060XT-Hackintosh-macOS/releases)
[![CI](https://img.shields.io/github/actions/workflow/status/ekremx25/9070XT-9060XT-Hackintosh-macOS/ci.yml?branch=main&style=flat-square&label=CI)](https://github.com/ekremx25/9070XT-9060XT-Hackintosh-macOS/actions/workflows/ci.yml)
[![License](https://img.shields.io/badge/license-MIT%20%2B%20third--party-blue?style=flat-square)](THIRD-PARTY.md)

**English** · [Türkçe](README.tr.md) · [中文](README.zh-CN.md)

</div>

![League of Legends on an RX 9070 XT under macOS Tahoe 26.7.3 (4K, 196 FPS)](docs/images/lol-rx9070xt.jpg)
*League of Legends on an RX 9070 XT, macOS Tahoe 26.7.3, 4K: 196 FPS (rc7m, Metal 285). This is a result from that build and setup.*

## Overview

An open driver stack that runs the macOS 26 (Tahoe) desktop on an AMD RDNA4 graphics card in an OpenCore PC.

| Card | Status |
|---|---|
| RX 9070 / RX 9070 XT (Navi 48) | RX 9070 XT validated on the developer's machine; board-specific reports below |
| RX 9060 XT (Navi 44) | Experimental; testers have run desktop, Metal, hardware video and DisplayPort + HDMI on specific boards. Monitor routing and refresh-rate limits remain board-dependent |

Read the current release notes and [known issues](docs/KNOWN_ISSUES.md) for your card and display layout.

## Current release — 0.10.3

Download **RDNA4-macOS-0.10.3.dmg** and **SHA256SUMS-0.10.3.txt** from the release page.
[Release notes and downloads](https://github.com/ekremx25/9070XT-9060XT-Hackintosh-macOS/releases/tag/v0.10.3)

> **After installation:** Restart. In EFI `config.plist`, set OpenCore `UEFI → Output → Resolution` to `3840x2160` for a 4K monitor or `2560x1440` for a 1440p monitor, using a supported mode. Set desktop resolution and refresh rate separately in macOS System Settings → Displays. For normal use, turn off **Busy boost** and **GPU clock floor → Use a floor** in RDNA4 Control → Performance.

<img src="docs/images/rdna4-control-performance-cropped.png" alt="RDNA4 Control Performance: Busy boost off; GPU clock floor is still enabled in this example, so uncheck Use a floor for normal use" width="760">

0.10.3 combines the tester-confirmed HDMI second-display and refresh-rate fixes (#15, #27) with HDMI video decode on the developer's RX 9070 XT. Kernel 0.1.182 and Metal 298 are included. 0.10.2 fixed iPhone Simulator Metal device discovery by admitting the CoreSimulator service and its GPU helpers at their standard paths. Liquid Glass rendering and button interaction were verified on RX 9070 XT with Xcode 26.5 / iOS 26.5. It retains the 0.10.1 wallpaper and shader deadline fixes and the 0.10.0 driver binaries; the broader validation below describes that base release.

- Kernel 0.1.174, RDNA4FB 0.0.65, Metal 297, video bridge 0.5.14 and AV1/VP9 plug-in 0.2.3.
- DisplayPort recovery, shutdown/DPMS, WebGPU/MSAA, IOSurface readback, compute dependencies, memory allocation and video-session fixes from #17–#23.
- Atomic shader-cache publication and validation. The xlat12 entry file is 532 lines; its largest implementation part is 771 lines.
- On the RX 9070 XT, 85/85 Metal GPU tests, Safari WebGPU compute and PNG readback passed. The release source tree passed all four CI jobs through #25.

The DMG retains the tested RADV binaries. #16's Navi44 Mesa identification change is included in source and has not been compiled into those binaries. GPU-written indirect dispatch arguments still have a ThreadsDynamic limitation. The separate issue #15 HDMI-B trial is outside 0.10.0. RX 9060 XT, sleep/wake and the new video paths have not completed this release's full hardware validation. See the release notes for the remaining video and IRQ findings.

Earlier releases and test results are recorded in the [changelog](CHANGELOG.md).

## Requirements

- An OpenCore PC with an AMD Radeon RX 9070, RX 9070 XT or RX 9060 XT.
- macOS 26 Tahoe. The recorded test systems use 26.7.2 and 26.7.3.
- About 2 GB of free disk space, an administrator account and a working EFI backup on a USB stick.
- OpenCore `Misc -> Security -> Vault` set to `Optional` and `csr-active-config` set to `03000000`.

AMFI stays enabled. The SIP setting disables two protections, allowing untrusted kexts and writes to protected filesystem locations. Review the security changes before installing. [Security details](SECURITY.md)

The macOS 27 port has its own release history and installation instructions. [macOS 27 repository](https://github.com/ekremx25/9070XT-Hackintosh-macOS27)

## Install or update

1. Download the DMG and its versioned checksum file from the release page. Check the DMG's SHA-256 against that file.
2. Read `READ FIRST.txt` in the DMG and back up your EFI folder to a USB stick.
3. Open **RDNA4 Install**. If macOS blocks it, use the steps in the installation guide. For an existing installation, choose **Update**.
4. Review the changes, enter your password in macOS's dialog and restart. If macOS requests approval for RDNA4FB, allow it in **System Settings -> Privacy & Security**.
5. If you use a 4K monitor, set OpenCore `UEFI -> Output -> Resolution` in your EFI `config.plist` to `3840x2160`; for a 2K/1440p monitor use `2560x1440`. Back up the EFI first, and choose a resolution your monitor supports. This is the OpenCore boot display setting; set the desktop resolution and refresh rate separately in macOS System Settings -> Displays.
6. In RDNA4 Control -> Performance, turn off **Busy boost** and uncheck **Use a floor** under GPU clock floor for normal use. A clock floor holds the GPU at a minimum frequency and raises idle power.
7. After the first boot, wait about three minutes before opening applications. [First-boot details](docs/INSTALL.md#good-to-know-before-you-start)

The installer modifies your OpenCore `config.plist`, keeps a backup and adds a recovery entry to the boot menu. Disable conflicting RDNA4 drivers or GPU patches before installing. [Installation guide](docs/INSTALL.md) · [Manual installation](installer/README-INSTALL.md#manual-install-for-experts)

### Going back

When macOS starts, open **Applications -> RDNA4 -> RDNA4 Uninstall** to remove the driver and restore your original OpenCore configuration. If the desktop does not appear, choose **RDNA4: Remove the driver (restore the pre-install config)** in the OpenCore menu, or boot from your EFI backup. [Manual uninstall](installer/README-INSTALL.md#manual-uninstall)

## Features and recorded validation

These results cover specific releases and hardware layouts. The 0.10.0 validation scope is described above.

| Area | Recorded behavior |
|---|---|
| Desktop and Metal | WindowServer and applications use Metal; OpenGL uses Apple's GL-on-Metal renderer |
| Displays | A reference 4K DisplayPort monitor at 160 Hz with a second display at 165 Hz; EDID-based mode lists and layout-dependent HDMI modes |
| Hot-plug | Second-display plug, unplug and move tests, including video playback; main-display moves are opt-in |
| Web graphics | WebGL, Safari WebGPU compute and PNG readback; see release notes for version-specific checks |
| Scaled HiDPI | Scaled drawing modes on the reference 4K monitor |
| Video | H.264/HEVC decode and encode, VP9 and AV1 paths; hardware availability depends on codec, resolution, application and release validation |
| Fans | Automatic card curve, Quiet/Cool presets, fans always on and a custom five-point curve |
| Sensors | Accelerator statistics and optional VirtualSMC integration; RX 9060 XT telemetry has its own settings |

Settings for HDR, VRR, fans, video and sensors are documented in the settings guide. [Settings](docs/SETTINGS.md)

## Cards it has run on

| Card | Board | Recorded use | Reported with |
|---|---|---|---|
| RX 9070 XT | PowerColor (PCI subsystem 148c:2435) | Developer's daily system; 4K 160 Hz + 1080p 165 Hz on DisplayPort; 0.10.0 GPU checks described above | 0.1.9, 0.10.0 |
| RX 9070 XT | XFX, including a Swift | User reports of desktop with Metal and 2560×1440 at 144 Hz on DisplayPort | rc6c–rc6v, issues [#2](https://github.com/ekremx25/9070XT-9060XT-Hackintosh-macOS/issues/2) and [#3](https://github.com/ekremx25/9070XT-9060XT-Hackintosh-macOS/issues/3) |
| RX 9060 XT | Sapphire PULSE (1da2:a493) | Tester reports of desktop/Metal, DisplayPort + HDMI, HDMI alone and hardware video; Geekbench Metal results 89,469 and 97,573; a 16 GB card with a 2560×1440 DP display reported fine on 0.1.9 | rc4r–rc6x, 0.1.9 |
| RX 9060 XT | Sapphire Nitro+ 16 GB | A user reported HDMI dark when DisplayPort was on, plus a 240 Hz ceiling on a 310 Hz monitor. HDMI second display and 120/240 Hz switching confirmed by tester with hdmi trials; 310 Hz was not confirmed | 0.1.9, issue [#15](https://github.com/ekremx25/9070XT-9060XT-Hackintosh-macOS/issues/15) |

| RX 9070 XT | Sapphire PURE 16 GB | Tester confirmed HDMI second display and 2560×1440 at 165 Hz on DisplayPort with a 1080p HDMI display connected (#27) | 0.10.2-hdmi7 |

## Documentation

| Document | Read it when |
|---|---|
| [Install and first start](docs/INSTALL.md) | Before installing or updating |
| [Settings guide](docs/SETTINGS.md) | HDR, color, rotation, VRR, fans, Safari, AV1 and switches |
| [Known issues](docs/KNOWN_ISSUES.md) | Checking a fault or a layout limitation |
| [Changelog](CHANGELOG.md) | Looking up changes and older validation results |
| [Repository layout and building](docs/BUILDING.md) | Building or navigating the source |
| [Release verification](docs/RELEASE.md) | Checking packaged files against source |
| [Contributing](CONTRIBUTING.md) | Reporting a problem or submitting a change |
| [Security](SECURITY.md) | Understanding installation security changes |

## Reporting a problem

Open an issue with your release, card model, macOS version, monitors and connections, and attach the zip from **RDNA4 Report**. [Issue form](https://github.com/ekremx25/9070XT-9060XT-Hackintosh-macOS/issues/new/choose) · [Contributing](CONTRIBUTING.md)

## Credits

This work builds on the Navi48 / Cobalt64 bases, RDNA4FB (Sunneva N. Mariu), Mesa RADV, metal2vulkan (Anees Iqbal) with NullMoth Systems' changes, AMD's Linux amdgpu code and firmware, Lilu, OpenCore, AMFIAnchor (acidanthera, b00t0x), and rcodesign (Gregory Szorc).

AV1/VP9 parser and plug-in structure, and the YouTube userscript, use work from DrogaBox and Izzy's project. [vcn-video-decoders](https://github.com/wh0ami7/vcn-video-decoders) · [MIT notice](LICENSES/vcn-video-decoders-MIT-LICENSE.txt)

Thank you **Zephyr-Lyu** for #17–#23 and recovery dependencies, and **moka12579** for #16 and earlier ETS2/sensor work. Special thanks to **Roigo** and **moka6483** for testing and help, and to everyone sending hardware reports.

## License

The project's own code uses the MIT License. Components from other projects retain their licences, including LGPL-3.0-or-later, BSD-3-Clause, MIT and AMD's firmware terms. The repository includes their notices and licence texts. [Project license](LICENSE) · [Third-party components](THIRD-PARTY.md) · [License texts](LICENSES/)

## Support the project

If this project helps you, a small donation would mean a lot: I'd like to buy a plane ticket to spend New Year's with my family. Thank you! 🙂

- **PayPal:** [$5](https://paypal.me/EdenEko/5USD) · [$10](https://paypal.me/EdenEko/10USD) · [$15](https://paypal.me/EdenEko/15USD) · [$20](https://paypal.me/EdenEko/20USD) · [any amount](https://paypal.me/EdenEko)
- **USDT (TRC20 / Tron):** `TNgv4mS487ehi96rg5TF5Lgij9fbtASXMM` (TRC20 network only)
- **YouTube:** [LinuxLifeX](https://www.youtube.com/@LinuxLifeX)
