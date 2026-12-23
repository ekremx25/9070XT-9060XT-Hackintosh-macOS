<div align="center">

# macOS RDNA4 驱动

**在 macOS Tahoe 上运行 AMD Radeon RX 9070 · RX 9070 XT · RX 9060 XT（黑苹果 / OpenCore）**

内核驱动 · 显示 · Metal · 视频解码与编码 · 一键安装

[![最新版本](https://img.shields.io/github/v/release/ekremx25/9070XT-9060XT-Hackintosh-macOS?style=flat-square&label=release)](https://github.com/ekremx25/9070XT-9060XT-Hackintosh-macOS/releases/latest)
[![下载量](https://img.shields.io/github/downloads/ekremx25/9070XT-9060XT-Hackintosh-macOS/total?style=flat-square)](https://github.com/ekremx25/9070XT-9060XT-Hackintosh-macOS/releases)
[![CI](https://img.shields.io/github/actions/workflow/status/ekremx25/9070XT-9060XT-Hackintosh-macOS/ci.yml?branch=main&style=flat-square&label=CI)](https://github.com/ekremx25/9070XT-9060XT-Hackintosh-macOS/actions/workflows/ci.yml)
[![许可证](https://img.shields.io/badge/license-MIT%20%2B%20third--party-blue?style=flat-square)](THIRD-PARTY.md)

[English](README.md) · [Türkçe](README.tr.md) · **中文**

</div>

![RX 9070 XT 在 macOS Tahoe 26.7.3 上运行英雄联盟，4K，196 FPS](docs/images/lol-rx9070xt.jpg)
*RX 9070 XT，macOS Tahoe 26.7.3，4K，196 FPS（rc7m，Metal 285）。此结果对应当时的版本和硬件配置。*

## 概述

在使用 OpenCore 的 PC 上，用 AMD RDNA4 显卡运行 macOS 26（Tahoe）桌面的开源驱动。

| 显卡 | 状态 |
|---|---|
| RX 9070 / RX 9070 XT（Navi 48） | RX 9070 XT 已在开发者的机器上验证；具体板卡记录见下文 |
| RX 9060 XT（Navi 44） | 测试者在特定板卡上运行过桌面、Metal、硬件视频及 DP + HDMI。显示输出和刷新率限制取决于板卡 |

请根据显卡和显示器连接方式阅读当前版本说明与已知问题。[已知问题](docs/KNOWN_ISSUES.md)

## 当前版本 — 0.10.8

从版本页面下载 **RDNA4-macOS-0.10.8.dmg** 和 **SHA256SUMS-0.10.8.txt**。
[版本说明与下载](https://github.com/ekremx25/9070XT-9060XT-Hackintosh-macOS/releases/tag/v0.10.8)

- **窗口和桌面切换更流畅** — 调整窗口大小和切换桌面时会卡顿，开启 HDR 时最明显。驱动此前把新窗口的图像放在系统内存里，并且每秒约 55 次把 macOS 生成的整个桌面图像复制到系统内存。现在两者都保留在显卡上。已在 RX 9070 XT 和 4K 160 Hz 显示器上测试：切换桌面时，一帧等待显卡的时间最多 32 毫秒，此前最多 176 毫秒。
- **只接一台 DisplayPort 显示器时的硬件视频（RX 9070 / 9070 XT）** — 如果唯一的显示器不是我们测试过的 4K 型号，显卡的视频引擎在任何刷新率下都无法启动，视频由处理器解码。现在像素时钟不超过 533 MHz 时可以启动，例如 2560x1440 的 60 Hz 或 120 Hz。一位测试者已在 60 Hz 下用 Chrome 播放 4K VP9 确认。2560x1440 的 144 Hz 超过此限制；如想尝试，请添加 boot-arg `navi48-vcnpix=610`，如果画面异常请移除。
- **Minecraft 自动使用显卡** — Minecraft 使用启动器自行下载的 Java 运行。驱动此前不认识这个程序，游戏只能由处理器绘制，因此会卡死。现在可以识别 Mojang 启动器和 Legacy Launcher 的 Java。Minecraft 26.4.1（Vulkan）在 RX 9070 XT 上以 5120x2880 运行，约 107 fps。
- **Vulkan 游戏** — RDNA4 自带的 Vulkan 驱动现在包含 moka12579 的两项修复：Euro Truck Simulator 2 不再因为很大的反射图像而循环申请内存；RX 9060 XT 能被正确识别。完成的画面在送往屏幕时现在保留在显卡上；自 12 月 11 日以来，它们一直经过系统内存。在 RX 9070 XT 上以 2560x1440 运行 Euro Truck Simulator 2 时，帧率从 80-85 fps 提高到 110-120 fps。只有在 RDNA4 Vulkan Games 中切换过的游戏才使用此驱动。
- **RX 9060 XT** — 游戏占满显卡时，桌面现在会优先处理，与 RX 9070 系列相同。尚未在该显卡上测量效果。
- **已知问题** — 本版本未在 RX 9060 XT 上测试。旧版 Minecraft（1.21 及更早）使用 OpenGL 绘制，处理器负担比使用 Vulkan 的 26.2 及更新版本大得多。开启 HDR 时屏幕可能短暂变黑。
- **安装** — 请保留可启动的 EFI 备份。使用 `SHA256SUMS-0.10.8.txt` 校验下载文件，打开 `RDNA4-macOS-0.10.8.dmg`，运行 RDNA4 Install 后重启。如果 macOS 询问，请在重启前到“系统设置 > 隐私与安全性”中允许系统扩展。可选工具 RDNA4 Control 1.2.3 和 Adobe AMD Fix 1.2 保持不变。

0.10.7（流畅的 HDR、DisplayPort 声音）和 0.10.6（10 位颜色、三屏睡眠、正常关机）带来的改进见[更新日志](CHANGELOG.md)。

## 安装要求

- 使用 OpenCore 的 PC，安装 AMD Radeon RX 9070、RX 9070 XT 或 RX 9060 XT。
- macOS 26 Tahoe；已记录的测试系统使用 26.7.2、26.7.3 和 26.7.4。
- 约 2 GB 可用磁盘空间、管理员账户，以及 U 盘中的可用 EFI 备份。
- OpenCore 的 `Misc -> Security -> Vault` 设置为 `Optional`，`csr-active-config` 设置为 `03000000`。

AMFI 保持启用。上述 SIP 配置关闭了允许不受信任 kext 和写入受保护文件系统位置的两项保护。安装前请阅读安全变更说明。[安全说明](SECURITY.md)

macOS 27 移植版有独立的版本记录与安装步骤。[macOS 27 仓库](https://github.com/ekremx25/9070XT-Hackintosh-macOS27)

## 安装或更新

1. 从版本页面下载 DMG 和带版本号的校验文件，核对 DMG 的 SHA-256。
2. 阅读 DMG 中的 `READ FIRST.txt`，把 EFI 文件夹备份到 U 盘。
3. 打开 **RDNA4 Install**。如 macOS 阻止打开，请按安装指南操作。已有安装选择 **Update**。
4. 查看变更，在 macOS 自己的对话框中输入密码，然后重启。如系统要求允许 RDNA4FB，请在 **系统设置 -> 隐私与安全性** 中允许。
5. 首次启动后，等待约三分钟再打开应用。[首次启动说明](docs/INSTALL.md#good-to-know-before-you-start)

安装程序修改 OpenCore 的 `config.plist`，保存备份并添加恢复启动菜单项。安装前请停用冲突的 RDNA4 驱动或 GPU 补丁。[安装指南](docs/INSTALL.md) · [手动安装](installer/README-INSTALL.md#manual-install-for-experts)

### 恢复或卸载

可以进入 macOS 时，打开 **Applications -> RDNA4 -> RDNA4 Uninstall** 卸载驱动并还原原始 OpenCore 配置。桌面无法出现时，在 OpenCore 菜单选择 **RDNA4: Remove the driver (restore the pre-install config)**，或从 EFI 备份启动。[手动卸载](installer/README-INSTALL.md#manual-uninstall)

## 功能与验证记录

下列记录对应特定版本和硬件配置。0.10.0 的验证范围见上文。

| 项目 | 已记录的行为 |
|---|---|
| 桌面与 Metal | WindowServer 和应用使用 Metal；OpenGL 通过 Apple 的 GL-on-Metal 渲染器运行 |
| 显示器 | 参考 4K DP 显示器 160 Hz，副屏 165 Hz；根据 EDID 列出模式，HDMI 模式取决于显示布局 |
| 热插拔 | 副屏插拔与换接口测试，包括视频播放时；主屏换接口需要选择启用 |
| 网页图形 | WebGL、Safari WebGPU 计算和 PNG 回读；各版本检查见版本说明 |
| 缩放 HiDPI | 参考 4K 显示器上的缩放绘制模式 |
| 视频 | H.264/HEVC 解码与编码、VP9 和 AV1 路径；硬件可用性取决于编码格式、分辨率、应用与版本验证 |
| 风扇 | 显卡自动曲线、Quiet/Cool 预设、常转及自定义五点曲线 |
| 传感器 | 加速器统计和可选 VirtualSMC 集成；RX 9060 XT 遥测有独立设置 |

HDR、VRR、风扇、视频和传感器设置见指南。[设置指南](docs/SETTINGS.md)

## 运行过的板卡

| 显卡 | 板卡 | 使用记录 | 对应版本 |
|---|---|---|---|
| RX 9070 XT | PowerColor（PCI 子系统 148c:2435） | 开发者日常使用，DP 4K 160 Hz + 1080p 165 Hz；上述 0.10.0 GPU 检查 | 0.1.9、0.10.0 |
| RX 9070 XT | XFX，包括 Swift | 用户报告 Metal 桌面和 DP 2560×1440 144 Hz | rc6c–rc6v，[#2](https://github.com/ekremx25/9070XT-9060XT-Hackintosh-macOS/issues/2)、[#3](https://github.com/ekremx25/9070XT-9060XT-Hackintosh-macOS/issues/3) |
| RX 9060 XT | Sapphire PULSE（1da2:a493） | 测试者报告桌面/Metal、DP + HDMI、仅 HDMI 与硬件视频；Geekbench Metal 89,469 和 97,573；16 GB 板卡配 DP 2560×1440 显示器报告 0.1.9 正常 | rc4r–rc6x、0.1.9 |
| RX 9060 XT | Sapphire Nitro+ 16 GB | 用户报告 DP 启用时 HDMI 黑屏，以及 310 Hz 显示器最高仅列出 240 Hz；正在检查独立试验 | 0.1.9，[#15](https://github.com/ekremx25/9070XT-9060XT-Hackintosh-macOS/issues/15) |

## 文档

| 文档 | 适用场景 |
|---|---|
| [安装与首次启动](docs/INSTALL.md) | 安装或更新之前 |
| [设置指南](docs/SETTINGS.md) | HDR、色彩、旋转、VRR、风扇、Safari、AV1 与各开关 |
| [已知问题](docs/KNOWN_ISSUES.md) | 排查故障或显示布局限制 |
| [更新日志](CHANGELOG.md) | 查看版本变化与以往验证记录 |
| [仓库结构与编译](docs/BUILDING.md) | 编译和浏览源码 |
| [安装包验证](docs/RELEASE.md) | 比较软件包与源码 |
| [贡献指南](CONTRIBUTING.md) | 报告问题或提交变更 |
| [安全说明](SECURITY.md) | 了解安装带来的安全变化 |

## 报告问题

提交 issue 时写明驱动版本、板卡型号、macOS 版本、显示器和连接方式，并附上 **RDNA4 Report** 生成的 ZIP。[问题表单](https://github.com/ekremx25/9070XT-9060XT-Hackintosh-macOS/issues/new/choose) · [贡献指南](CONTRIBUTING.md)

## 致谢

本项目建立在 Navi48 / Cobalt64、RDNA4FB（Sunneva N. Mariu）、Mesa RADV、包含 NullMoth Systems 修改的 metal2vulkan（Anees Iqbal）、AMD Linux amdgpu 代码和固件、Lilu、OpenCore、AMFIAnchor（acidanthera、b00t0x）以及 rcodesign（Gregory Szorc）的工作之上。

AV1/VP9 解析器、插件结构和 YouTube 用户脚本使用了 DrogaBox 与 Izzy 的工作。[vcn-video-decoders](https://github.com/wh0ami7/vcn-video-decoders) · [MIT 声明](LICENSES/vcn-video-decoders-MIT-LICENSE.txt)

感谢 **Zephyr-Lyu** 的 #17–#23 与恢复依赖，以及 **moka12579** 的 #16 和此前 ETS2/传感器工作。特别感谢 **Roigo** 和 **moka6483** 的测试与帮助，以及所有提交硬件报告的用户。

## 许可证

项目自有代码使用 MIT 许可证。第三方组件保留各自的许可证，包括 LGPL-3.0-or-later、BSD-3-Clause、MIT 和 AMD 固件条款。相关声明和许可证全文保存在仓库中。[项目许可证](LICENSE) · [第三方组件](THIRD-PARTY.md) · [许可证全文](LICENSES/)

## 支持项目

如果本项目对你有帮助，小额捐赠将对我意义重大。我想买一张机票，与家人共度新年。谢谢！🙂

- **PayPal:** [$5](https://paypal.me/EdenEko/5USD) · [$10](https://paypal.me/EdenEko/10USD) · [$15](https://paypal.me/EdenEko/15USD) · [$20](https://paypal.me/EdenEko/20USD) · [自定义金额](https://paypal.me/EdenEko)
- **USDT（TRC20 / Tron）:** `TNgv4mS487ehi96rg5TF5Lgij9fbtASXMM`（仅限 TRC20 网络）
- **YouTube:** [LinuxLifeX](https://www.youtube.com/@LinuxLifeX)
