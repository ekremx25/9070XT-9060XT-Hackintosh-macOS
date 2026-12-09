<div align="center">

# macOS RDNA4 驱动

**在 macOS Tahoe 上运行 AMD Radeon RX 9070 · RX 9070 XT · RX 9060 XT（黑苹果 / OpenCore）**

内核驱动 · 显示 · Metal · 视频解码与编码 · 一键安装

[English](README.md) · [Türkçe](README.tr.md) · **中文**

</div>

## 概述

在使用 OpenCore 的 PC 上，用 AMD RDNA4 显卡运行 macOS 26（Tahoe）桌面的开源驱动。

| 显卡 | 状态 |
|---|---|
| RX 9070 / RX 9070 XT（Navi 48） | **支持**：已在开发者的机器上验证 |
| RX 9060 XT（Navi 44） | **实验性**：测试者的显卡上桌面、Metal 和双显示器可用；见 [已知问题](docs/KNOWN_ISSUES.md) |

> [!IMPORTANT]
> **安装前请先把 EFI 文件夹备份到 U 盘。** 安装程序会修改 OpenCore 的 `config.plist`（会自动备份并添加一个可还原的启动菜单项）。
> 请先阅读 DMG 中的 `READ FIRST.txt`。风险自负。

> [!NOTE]
> **macOS 27.2（Golden Gate）：** RX 9070 / 9070 XT 在 macOS 27 上的驱动在单独的仓库：
> [9070XT-Hackintosh-macOS27](https://github.com/ekremx25/9070XT-Hackintosh-macOS27)。

## 安装

1. 从 [Releases](https://github.com/ekremx25/9070XT-9060XT-Hackintosh-macOS/releases/latest) 下载 `RDNA4-macOS-<版本>.dmg`，并用 `SHA256SUMS.txt` 校验。
2. 阅读 DMG 中的 `READ FIRST.txt`，备份 EFI 文件夹。
3. 打开 **RDNA4 Install**（第一次：右键 → 打开），按步骤操作。
4. 重启。**首次启动后请等待约 3 分钟再打开应用。**

## 文档

- 安装与首次启动：[docs/INSTALL.md](docs/INSTALL.md)
- HDR、10 位桌面、色彩、旋转、风扇及各开关的设置：[docs/SETTINGS.md](docs/SETTINGS.md)（含中文）
- 已知问题：[docs/KNOWN_ISSUES.md](docs/KNOWN_ISSUES.md)
- 更新日志：[CHANGELOG.md](CHANGELOG.md)

## 致谢

特别感谢 **moka6483** 的测试与帮助。完整致谢与许可证见 [README.md](README.md#credits) 和 [THIRD-PARTY.md](THIRD-PARTY.md)。
