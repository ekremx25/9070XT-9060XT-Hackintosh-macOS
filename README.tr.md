<div align="center">

# macOS için RDNA4 sürücüsü

**macOS Tahoe'da AMD Radeon RX 9070 · RX 9070 XT · RX 9060 XT (Hackintosh / OpenCore)**

Çekirdek sürücüsü · Ekran · Metal · Video çözme ve kodlama · Tek tıkla kurulum

[![Son sürüm](https://img.shields.io/github/v/release/ekremx25/9070XT-9060XT-Hackintosh-macOS?style=flat-square&label=s%C3%BCr%C3%BCm)](https://github.com/ekremx25/9070XT-9060XT-Hackintosh-macOS/releases/latest)
[![İndirme](https://img.shields.io/github/downloads/ekremx25/9070XT-9060XT-Hackintosh-macOS/total?style=flat-square&label=indirme)](https://github.com/ekremx25/9070XT-9060XT-Hackintosh-macOS/releases)
[![CI](https://img.shields.io/github/actions/workflow/status/ekremx25/9070XT-9060XT-Hackintosh-macOS/ci.yml?branch=main&style=flat-square&label=CI)](https://github.com/ekremx25/9070XT-9060XT-Hackintosh-macOS/actions/workflows/ci.yml)
[![Lisans: MIT](https://img.shields.io/badge/lisans-MIT-blue?style=flat-square)](LICENSE)

[English](README.md) · **Türkçe** · [中文](README.zh-CN.md)

</div>

![macOS Tahoe 26.7.3'te RX 9070 XT ile League of Legends (4K, 196 FPS)](docs/images/lol-rx9070xt.jpg)
<p align="center"><em>RX 9070 XT ile League of Legends, macOS Tahoe 26.7.3, 4K: 196 FPS (rc7m, Metal 285).</em></p>

## Genel bakış

OpenCore kullanan bir PC'de macOS 26 (Tahoe) masaüstünü AMD RDNA4 ekran kartıyla çalıştıran açık bir sürücü yığını.

| Kart | Durum |
|---|---|
| RX 9070 / RX 9070 XT (Navi 48) | **Destekleniyor**: geliştiricinin bilgisayarında kanıtlandı |
| RX 9060 XT (Navi 44) | **Deneysel**: bir test kullanıcısının kartında masaüstü, Metal ve iki monitör çalışıyor; bkz. [Bilinen sorunlar](docs/KNOWN_ISSUES.md) |

> [!IMPORTANT]
> **Kurmadan önce EFI klasörünüzü bir USB belleğe yedekleyin.** Kurulum programı OpenCore `config.plist` dosyanızı düzenler.
> Bir yedek alır ve onu geri yükleyen bir açılış menüsü girdisi ekler, ama en güvenli dönüş yolu kendi yedeğinizdir.
> Önce DMG'deki `READ FIRST.txt` dosyasını okuyun. Kendi sorumluluğunuzdadır.

> [!NOTE]
> **macOS 27.2 (Golden Gate, NullMoth Liberator):** macOS 27'de RX 9070 / 9070 XT sürücüsü (bu deponun 0.1.3 kaynağından
> derlenen 0.1.4 paketi) ayrı depoda: [9070XT-Hackintosh-macOS27](https://github.com/ekremx25/9070XT-Hackintosh-macOS27).

## Gereksinimler

- AMD Radeon RX 9070, RX 9070 XT ya da RX 9060 XT takılı, OpenCore kullanan bir PC
- macOS 26 Tahoe (macOS 27 için yukarıdaki nota bakın)
- EFI klasörünüzün USB bellekte bir yedeği
- Yönetici hesabı (kurulum şifrenizi bir kez ister)

Kurulumun neleri değiştirdiği ve nasıl geri alınacağı: [docs/INSTALL.md](docs/INSTALL.md).

## Kurulum

1. [Releases](https://github.com/ekremx25/9070XT-9060XT-Hackintosh-macOS/releases/latest) sayfasından
   `RDNA4-macOS-<sürüm>.dmg` dosyasını indirin ve `SHA256SUMS.txt` ile doğrulayın.
2. DMG'deki `READ FIRST.txt` dosyasını okuyun ve EFI klasörünüzü yedekleyin.
3. **RDNA4 Install** uygulamasını açın (ilk seferde: sağ tık → Aç) ve adımları izleyin.
4. Yeniden başlatın. **İlk açılıştan sonra uygulamaları açmadan önce yaklaşık 3 dakika bekleyin**
   (ayrıntılar: [docs/INSTALL.md](docs/INSTALL.md#good-to-know-before-you-start)).

Elle kurmak mı istiyorsunuz? Her adım
[installer/README-INSTALL.md → Manual install](installer/README-INSTALL.md#manual-install-for-experts) bölümünde yazıyor.

## Neler çalışıyor

RX 9070 XT ve macOS Tahoe 26.7 üzerinde kanıtlandı.

| Alan | Durum |
|---|---|
| Masaüstü | WindowServer kartta (Metal) çalışır; AMFI ve SIP açık kalır (her Mac kendi Metal paketini imzalar) |
| Ekranlar | DisplayPort'ta 4K 160 Hz + ikinci monitörde 165 Hz; modlar ve yenileme hızları monitörün EDID'inden; HDMI 2.0'da 165 Hz'e kadar |
| Sıcak takma | İkinci monitör çalışırken takılabilir, çıkarılabilir ya da taşınabilir, video oynarken de |
| Metal | Uygulamalar için Metal; OpenGL, Apple'ın GL-on-Metal katmanı üzerinden |
| WebGL | Edge'de Google Haritalar (vektör harita): 3B dokular ve mipmap'leri, MSAA, tamsayı vertex öznitelikleri |
| Ölçekli HiDPI | Ölçekli modda 4K (ör. 3008×1692): ekrana sadece bitmiş kareler gelir, cam kenar çubukları titremez |
| Video çözme | Kartın VCN'inde H.264, HEVC (Main / Main10) ve VP9: Edge, Brave, Firefox, VLC, QuickTime; Safari ve Edge'de AV1 (8/10 bit, 4096×2304'e kadar). Bkz. [AV1 donanım çözme](docs/SETTINGS.md#av1-hardware-decoding-youtube-safari-edge) |
| Video kodlama | VideoToolbox üzerinden H.264 ve HEVC donanım kodlayıcıları (OBS, ffmpeg `*_videotoolbox`) |
| Fanlar | Varsayılan olarak kartın kendi eğrisi; RDNA4 Settings'te Sessiz / Serin ön ayarları, "fanlar hep açık" ve beş noktalı özel eğri |
| Sıcaklıklar | Sıcak nokta ve fan her zaman; video motoru boştayken kenar / bellek / güç; `tools/smcnavi48gpu` ile iStat Menus için SMC anahtarları |

Bir şey çalışmıyor mu? Önce [Bilinen sorunlar](docs/KNOWN_ISSUES.md) sayfasına bakın.

## Belgeler

| Belge | Ne zaman okunur |
|---|---|
| [Kurulum ve ilk açılış](docs/INSTALL.md) | Kurmadan önce: kurulumun değiştirdikleri, ilk açılış, busy boost |
| [Ayarlar rehberi](docs/SETTINGS.md) | HDR, 10 bit, renkler, döndürme, VRR, fanlar, Safari, AV1, eski davranışa dönüş |
| [Bilinen sorunlar](docs/KNOWN_ISSUES.md) | Bir şey çalışmadığında |
| [Sürüm notları](CHANGELOG.md) | Her sürümde ne değişti |
| [Depo yapısı ve derleme](docs/BUILDING.md) | Geliştiriciler: klasörler, lisanslar, derleme ve test |
| [Sürümler nasıl hazırlanır ve doğrulanır](docs/RELEASE.md) | DMG'de ne var ve bu kaynakla nasıl doğrulanır |
| [Katkıda bulunma](CONTRIBUTING.md) | Sorun bildirme, yeni kart test etme, değişiklik gönderme |
| [Güvenlik](SECURITY.md) | Kurulumun macOS güvenliğinde değiştirdikleri, güvenlik açığı bildirme |

## Sorun bildirme

Bir [issue](https://github.com/ekremx25/9070XT-9060XT-Hackintosh-macOS/issues/new/choose) açın ve **RDNA4 Report**'un
oluşturduğu zip dosyasını ekleyin (seri numarası, kullanıcı adı ya da başka kayıt içermez). Bkz. [CONTRIBUTING.md](CONTRIBUTING.md).

## Teşekkürler

Bu çalışma şunların üzerine kuruludur: Navi48 / Cobalt64 başlangıç tabanları, RDNA4FB (Sunneva N. Mariu), Mesa RADV,
NullMoth Systems'in değişiklikleriyle metal2vulkan (Anees Iqbal), AMD'nin açık Linux amdgpu sürücüsü ve firmware'i, Lilu,
OpenCore ve AMFIAnchor (acidanthera, b00t0x) ve rcodesign (Gregory Szorc).

AV1 / VP9 donanım çözme için AV1 ayrıştırıcısı, VideoToolbox eklentisinin yapısı (AV1 ve VP9) ve YouTube betiği
[wh0ami7/vcn-video-decoders](https://github.com/wh0ami7/vcn-video-decoders) projesinden (**DrogaBox** ve **Izzy**, MIT) alınmıştır.

Test ve yardımları için **Roigo** ve **moka6483**'e özel teşekkürler.

## Lisans

Projenin kendi kodu [MIT Lisansı](LICENSE) ile yayımlanmıştır. Başka projelerden gelen bileşenler kendi lisanslarını korur
(LGPL-3.0-or-later, BSD-3-Clause, MIT, AMD'nin yeniden dağıtılabilir firmware lisansı ve diğerleri): bkz.
[THIRD-PARTY.md](THIRD-PARTY.md) ve [LICENSES/](LICENSES/). Bu depoda Apple yazılımı yoktur.

## Projeye destek

Bu proje işinize yaradıysa küçük bir bağış benim için çok şey ifade eder: Yılbaşını ailemle geçirmek için bir uçak bileti almak
istiyorum. Teşekkürler! 🙂

- **PayPal:** [5 $](https://paypal.me/EdenEko/5USD) · [10 $](https://paypal.me/EdenEko/10USD) · [15 $](https://paypal.me/EdenEko/15USD) · [20 $](https://paypal.me/EdenEko/20USD) · [istediğiniz miktar](https://paypal.me/EdenEko)
- **USDT (TRC20 / Tron):** `TNgv4mS487ehi96rg5TF5Lgij9fbtASXMM`
  (sadece TRC20 ağından gönderin; başka ağdan gönderilen para kaybolabilir)
