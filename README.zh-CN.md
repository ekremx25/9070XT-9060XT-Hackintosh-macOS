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

## 当前版本 — 0.10.6

从版本页面下载 **RDNA4-macOS-0.10.6.dmg** 和 **SHA256SUMS-0.10.6.txt**。
[版本说明与下载](https://github.com/ekremx25/9070XT-9060XT-Hackintosh-macOS/releases/tag/v0.10.6)

- **4K DisplayPort 显示器的 HDR** — 4K 显示器作为第二台 DisplayPort 显示器时也支持 HDR，从登录界面起颜色即正确。已在 RX 9070 XT 上测试。
- **所有支持的显示器自动使用每色 10 位** — 在 RX 9070 / 9070 XT 上，只要 DisplayPort 显示器自身信息和连接都支持 10 位，macOS 会在登录后立即自动使用 10 位颜色。此前需要执行命令，且仅限主显示器。不要求 HDR。单独连接或作为第三台显示器的 HDMI 显示器保持 8 位。恢复 8 位：运行 DMG 中的 `Tools/depth 24`。
- **4K 与 1440p 显示器的启动分辨率** — 如果 OpenCore 的 `UEFI -> Output -> Resolution` 为空或宽度小于 2560 像素，RDNA4 Install 会将其设为 `Max`。此前 4K 主显示器以 1920x1080 启动时无法正常工作。您自行设置的更大数值会保留；卸载时恢复原值。
- **仅连接一台 HDMI 显示器** — 驱动此前会把唯一的 HDMI 显示器误认为第二台显示器，导致启动后没有加速。现已修复，并由一位测试者在 RX 9070 和 4K HDMI 显示器上确认。此布局下视频引擎也会被阻止；这第二项修复尚未在显卡上测试。
- **使用 `-v` 时启动缓慢** — 缓慢的启动控制台不再拖慢驱动：大部分日志只写入驱动自己的日志。
- **系统卷保持密封** — RDNA4 Install 不再向 macOS 系统卷添加 AV1 解码器，因此 `authenticated-root` 可以保持启用。没有它，Safari 仍可用显卡解码 H.264、HEVC 和 8 位 VP9。如果您已在使用 AV1 解码器，它会保留并更新。
- **三台显示器：画面不再互换** — RX 9070 / 9070 XT 连接两台 DisplayPort 显示器和一台 HDMI 显示器时，第二台与第三台显示器会显示对方的桌面。现已修复。如果仍然互换，请设置 NVRAM `navi48-m6order=2` 并重启。
- **三台显示器：睡眠** — HDMI 显示器在睡眠唤醒后没有画面；现在会与另外两台一起恢复。此外，唤醒后（常在注销之后）第二台和第三台显示器可能显示相同的画面，或在新旧画面之间来回切换。现已修复：驱动会通知 macOS 显示器已唤醒，并能识别新的显示表面。已在 RX 9070 XT 上连续多次睡眠测试。与之前相同，真正的睡眠需要已测试的 4K 主显示器；使用其他主显示器时，“睡眠”只会关闭屏幕。
- **关机** — 关机和重启时的花屏已消失，屏幕会直接变黑。
- **安装或更新后的首次启动** — 着色器准备期间，登录界面的部分区域可能显示为粉色。现在这些部分在准备好之前不会绘制。尚未在全新安装上确认。
- **HDMI 声音（可选，默认关闭）** — 在同样的三屏布局下，HDMI 显示器可以作为 macOS 的声音输出。默认不安装：请查看 DMG 中的 `HDMI Sound (optional)` 文件夹。仅在 RX 9070 XT 上用一台显示器测试过。在 RX 9060 XT 上为实验性功能，尚未测试。暂不支持 DisplayPort 声音。
- **已知问题** — HDR 与可变刷新率同时使用：画面可能轻微闪烁（在连接 4K 160 Hz 显示器的 RX 9070 XT 上出现）。请在“系统设置 > 显示器 > 刷新率”中选择固定刷新率，而不是“可变”，闪烁即会消失。开启 HDR 时屏幕也可能短暂变黑，正在调查。本版本未在 RX 9060 XT 上测试。
- **安装** — 请保留可启动的 EFI 备份。使用 `SHA256SUMS-0.10.6.txt` 校验下载文件，打开 `RDNA4-macOS-0.10.6.dmg`，运行 RDNA4 Install 后重启。可选工具 RDNA4 Control 1.2.3 和 Adobe AMD Fix 1.2 保持不变。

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
