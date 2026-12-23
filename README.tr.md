<div align="center">

# macOS için RDNA4 sürücüsü

**macOS Tahoe'da AMD Radeon RX 9070 · RX 9070 XT · RX 9060 XT (Hackintosh / OpenCore)**

Çekirdek sürücüsü · Ekran · Metal · Video çözme ve kodlama · Tek tıkla kurulum

[![Son sürüm](https://img.shields.io/github/v/release/ekremx25/9070XT-9060XT-Hackintosh-macOS?style=flat-square&label=release)](https://github.com/ekremx25/9070XT-9060XT-Hackintosh-macOS/releases/latest)
[![İndirmeler](https://img.shields.io/github/downloads/ekremx25/9070XT-9060XT-Hackintosh-macOS/total?style=flat-square)](https://github.com/ekremx25/9070XT-9060XT-Hackintosh-macOS/releases)
[![CI](https://img.shields.io/github/actions/workflow/status/ekremx25/9070XT-9060XT-Hackintosh-macOS/ci.yml?branch=main&style=flat-square&label=CI)](https://github.com/ekremx25/9070XT-9060XT-Hackintosh-macOS/actions/workflows/ci.yml)
[![Lisans](https://img.shields.io/badge/license-MIT%20%2B%20third--party-blue?style=flat-square)](THIRD-PARTY.md)

[English](README.md) · **Türkçe** · [中文](README.zh-CN.md)

</div>

![macOS Tahoe 26.7.3 üzerinde RX 9070 XT ile League of Legends, 4K, 196 FPS](docs/images/lol-rx9070xt.jpg)
*RX 9070 XT ile League of Legends, macOS Tahoe 26.7.3, 4K: 196 FPS (rc7m, Metal 285). Bu sonuç belirtilen sürüm ve sisteme aittir.*

## Genel bakış

OpenCore kullanan bir PC'de macOS 26 (Tahoe) masaüstünü AMD RDNA4 ekran kartıyla çalıştıran açık bir sürücü yığını.

| Kart | Durum |
|---|---|
| RX 9070 / RX 9070 XT (Navi 48) | RX 9070 XT geliştiricinin bilgisayarında doğrulandı; kart modeline göre kayıtlar aşağıdadır |
| RX 9060 XT (Navi 44) | Belirli kartlarda masaüstü, Metal, donanımla video ve DisplayPort + HDMI çalıştırıldı. Ekran yönlendirmesi ve yenileme hızı sınırları kart modeline bağlıdır |

Kartınız ve ekran düzeniniz için güncel sürüm notlarını ve bilinen sorunları okuyun. [Bilinen sorunlar](docs/KNOWN_ISSUES.md)

## Güncel sürüm — 0.10.8

Sürüm sayfasından **RDNA4-macOS-0.10.8.dmg** ve **SHA256SUMS-0.10.8.txt** dosyalarını indirin.
[Sürüm notları ve indirmeler](https://github.com/ekremx25/9070XT-9060XT-Hackintosh-macOS/releases/tag/v0.10.8)

- **Akıcı pencereler ve masaüstü geçişi** — Pencereleri büyütüp küçültürken ve masaüstleri arasında geçerken takılma oluyordu, en çok da HDR açıkken. Sürücü yeni pencere görüntülerini sistem belleğinde tutuyor, macOS'un bütün masaüstünden oluşturduğu görüntüyü de saniyede yaklaşık 55 kez oraya kopyalıyordu. İkisi de artık kartta kalıyor. RX 9070 XT ve 4K 160 Hz monitörle denendi: masaüstü geçişinde bir kare kartı en fazla 32 ms bekliyor, önceden 176 ms'ye kadar çıkıyordu.
- **Tek DisplayPort monitörde donanımla video (RX 9070 / 9070 XT)** — Denenen 4K model dışındaki tek bir monitörde kartın video motoru hiçbir yenileme hızında açılmıyor, videoları işlemci çözüyordu. Artık 533 MHz piksel saatine kadar açılıyor; örneğin 60 veya 120 Hz'de 2560x1440. Bir testçi 60 Hz'de Chrome'da 4K VP9 ile doğruladı. 144 Hz'de 2560x1440 bu sınırın üstünde; denemek için boot-arg `navi48-vcnpix=610` ekleyin, görüntü bozulursa kaldırın.
- **Minecraft ekran kartını kendiliğinden kullanıyor** — Minecraft, launcher'ının indirdiği bir Java ile çalışıyor. Sürücü bu programı tanımadığı için oyunu işlemci çiziyor ve oyun donuyordu. Mojang'ın launcher'ının ve Legacy Launcher'ın Java'sı artık tanınıyor. Minecraft 26.4.1 (Vulkan), RX 9070 XT'de 5120x2880 çözünürlükte yaklaşık 107 FPS ile çalıştı.
- **Vulkan oyunları** — RDNA4'ün kendi Vulkan sürücüsünde artık moka12579'un iki düzeltmesi var: Euro Truck Simulator 2 büyük yansıma görüntüsü yüzünden döngüye girip durmadan bellek istemiyor, RX 9060 XT de doğru tanınıyor. Hazır kareler ekrana giderken artık kartta kalıyor; 11 Aralık'tan beri sistem belleğinden geçiyordu. Euro Truck Simulator 2, RX 9070 XT'de 2560x1440 çözünürlükte 80-85 FPS'ten 110-120 FPS'e çıktı. Bu sürücüyü yalnızca RDNA4 Vulkan Games ile çevrilen oyunlar kullanır.
- **RX 9060 XT** — Bir oyun kartı meşgul ederken masaüstü artık RX 9070 ailesindeki gibi öncelikli. O kartta henüz ölçülmedi.
- **Bilinen sorunlar** — Bu sürüm RX 9060 XT üzerinde denenmedi. Eski Minecraft sürümleri (1.21 ve öncesi) OpenGL ile çiziyor ve Vulkan kullanan 26.2 ve sonrasına göre işlemciyi çok daha fazla yoruyor. HDR açılırken ekran kısa süre kararabilir.
- **Kurulum** — Önyüklenebilir bir EFI yedeği bulundurun. Dosyayı `SHA256SUMS-0.10.8.txt` ile doğrulayın, `RDNA4-macOS-0.10.8.dmg` dosyasını açın, RDNA4 Install'ı çalıştırıp yeniden başlatın. macOS sorarsa yeniden başlatmadan önce Sistem Ayarları > Gizlilik ve Güvenlik bölümünden sistem uzantılarına izin verin. İsteğe bağlı RDNA4 Control 1.2.3 ve Adobe AMD Fix 1.2 değişmedi.

0.10.7 (akıcı HDR, DisplayPort üzerinden ses) ve 0.10.6 (10 bit renk, üç ekranda uyku, temiz kapanış) ile gelenler [değişiklik günlüğünde](CHANGELOG.md).

## Gereksinimler

- AMD Radeon RX 9070, RX 9070 XT ya da RX 9060 XT takılı, OpenCore kullanan bir PC.
- macOS 26 Tahoe. Kayıtlı test sistemleri 26.7.2, 26.7.3 ve 26.7.4 kullanır.
- Yaklaşık 2 GB boş disk alanı, yönetici hesabı ve USB bellekte çalışan EFI klasörünüzün yedeği.
- OpenCore'da `Misc -> Security -> Vault` için `Optional`, `csr-active-config` için `03000000` değeri.

AMFI açık kalır. SIP ayarı, güvenilmeyen kext'lere ve korumalı dosya sistemi konumlarına yazmaya izin veren iki korumayı kapatır. Kurmadan önce güvenlik değişikliklerini inceleyin. [Güvenlik ayrıntıları](SECURITY.md)

macOS 27 portunun sürümleri ve kurulum talimatları ayrı depoda bulunur. [macOS 27 deposu](https://github.com/ekremx25/9070XT-Hackintosh-macOS27)

## Kurulum veya güncelleme

1. Sürüm sayfasından DMG'yi ve sürüm numaralı sağlama toplamı dosyasını indirin. DMG'nin SHA-256 değerini bu dosyayla karşılaştırın.
2. DMG'deki `READ FIRST.txt` dosyasını okuyun ve EFI klasörünüzü USB belleğe yedekleyin.
3. **RDNA4 Install** uygulamasını açın. macOS engellerse kurulum kılavuzundaki adımları izleyin. Mevcut kurulum için **Update** seçin.
4. Değişiklikleri inceleyin, parolanızı macOS'un penceresine girin ve yeniden başlatın. macOS RDNA4FB için izin isterse **Sistem Ayarları -> Gizlilik ve Güvenlik** bölümünden izin verin.
5. İlk açılışta uygulamaları açmadan önce yaklaşık üç dakika bekleyin. [İlk açılış ayrıntıları](docs/INSTALL.md#good-to-know-before-you-start)

Kurucu OpenCore `config.plist` dosyanızı düzenler, yedek alır ve açılış menüsüne bir kurtarma girdisi ekler. Kurmadan önce çakışan RDNA4 sürücülerini veya GPU yamalarını devre dışı bırakın. [Kurulum kılavuzu](docs/INSTALL.md) · [Elle kurulum](installer/README-INSTALL.md#manual-install-for-experts)

### Geri dönüş

macOS açılıyorsa **Applications -> RDNA4 -> RDNA4 Uninstall** sürücüyü kaldırır ve eski OpenCore yapılandırmasını geri getirir. Masaüstü gelmiyorsa OpenCore menüsünden **RDNA4: Remove the driver (restore the pre-install config)** girdisini seçin ya da EFI yedeğinizden açın. [Elle kaldırma](installer/README-INSTALL.md#manual-uninstall)

## Özellikler ve kayıtlı doğrulamalar

Bu sonuçlar belirli sürümlere ve donanım düzenlerine aittir. 0.10.0'ın doğrulama kapsamı yukarıda açıklanmıştır.

| Alan | Kayıtlı davranış |
|---|---|
| Masaüstü ve Metal | WindowServer ve uygulamalar Metal kullanır; OpenGL, Apple'ın GL-on-Metal katmanıyla çalışır |
| Ekranlar | Referans 4K DisplayPort monitörde 160 Hz, ikinci ekranda 165 Hz; EDID'ye göre modlar ve ekran düzenine bağlı HDMI modları |
| Çalışırken bağlantı | Video oynatımı sırasında da ikinci ekranı takma, çıkarma ve taşıma testleri; ana ekranı taşıma isteğe bağlıdır |
| Web grafikleri | WebGL, Safari WebGPU hesaplaması ve PNG okuması; sürüme özel kontroller sürüm notlarında |
| Ölçekli HiDPI | Referans 4K monitörde ölçekli çizim modları |
| Video | H.264/HEVC çözme ve kodlama, VP9 ve AV1 yolları; donanım kullanımı codec, çözünürlük, uygulama ve sürüm doğrulamasına bağlıdır |
| Fanlar | Kartın otomatik eğrisi, Quiet/Cool önayarları, sürekli fan ve özel beş noktalı eğri |
| Sensörler | Hızlandırıcı istatistikleri ve isteğe bağlı VirtualSMC; RX 9060 XT telemetrisinin ayrı ayarları vardır |

HDR, VRR, fan, video ve sensör ayarları kılavuzda açıklanır. [Ayarlar](docs/SETTINGS.md)

Açılış çözünürlüğü için bir şey yapmanız gerekmez: RDNA4 Install (0.10.6 ve sonrası) EFI `config.plist` içindeki OpenCore `UEFI -> Output -> Resolution` değeri boş veya 2560 pikselden darsa onu `Max` yapar. `Max` ile açılışta görüntü gelmezse monitörün desteklediği bir değer yazın (örneğin `3840x2160`, `2560x1440`); kurucu buna dokunmaz. macOS masaüstü çözünürlüğünü ve Hz değerini ayrıca Sistem Ayarları -> Ekranlar bölümünden ayarlayın.

RDNA4 Control -> Performance bölümünde normal kullanım için **Busy boost** seçeneğini kapatın ve **GPU clock floor -> Use a floor** işaretini kaldırın. Frekans tabanı boşta güç tüketimini artırır.

## Çalıştırıldığı kartlar

| Kart | Model | Kayıtlı kullanım | Bildirilen sürüm |
|---|---|---|---|
| RX 9070 XT | PowerColor (PCI alt sistem 148c:2435) | Geliştiricinin günlük sistemi; DisplayPort'ta 4K 160 Hz + 1080p 165 Hz; yukarıdaki 0.10.0 GPU kontrolleri | 0.1.9, 0.10.0 |
| RX 9070 XT | Swift dahil XFX | Metal masaüstü ve DisplayPort'ta 2560×1440 144 Hz kullanıcı bildirimleri | rc6c–rc6v, [#2](https://github.com/ekremx25/9070XT-9060XT-Hackintosh-macOS/issues/2) ve [#3](https://github.com/ekremx25/9070XT-9060XT-Hackintosh-macOS/issues/3) |
| RX 9060 XT | Sapphire PULSE (1da2:a493) | Masaüstü/Metal, DP + HDMI, yalnız HDMI ve donanımla video bildirimleri; Geekbench Metal sonuçları 89.469 ve 97.573; 16 GB kart ve 2560×1440 DP ekranla 0.1.9 sorunsuz bildirildi | rc4r–rc6x, 0.1.9 |
| RX 9060 XT | Sapphire Nitro+ 16 GB | DP açıkken HDMI karanlık ve 310 Hz monitörde 240 Hz sınırı bildirildi; HDMI ikinci ekran ve 120/240 Hz geçişleri tester tarafından doğrulandı; 310 Hz doğrulanmadı | 0.1.9, [#15](https://github.com/ekremx25/9070XT-9060XT-Hackintosh-macOS/issues/15) |

| RX 9070 XT | Sapphire PURE 16 GB | Tester, HDMI ikinci ekran bağlıyken DisplayPort üzerinde 2560×1440 165 Hz çalışmasını doğruladı (#27) | 0.10.2-hdmi7 |

## Belgeler

| Belge | Ne zaman okunmalı |
|---|---|
| [Kurulum ve ilk açılış](docs/INSTALL.md) | Kurmadan veya güncellemeden önce |
| [Ayarlar](docs/SETTINGS.md) | HDR, renk, döndürme, VRR, fanlar, Safari, AV1 ve anahtarlar |
| [Bilinen sorunlar](docs/KNOWN_ISSUES.md) | Hata veya ekran düzeni sınırını araştırırken |
| [Değişiklik günlüğü](CHANGELOG.md) | Sürümler ve önceki test sonuçları için |
| [Depo yapısı ve derleme](docs/BUILDING.md) | Kaynak kodu derlerken veya incelerken |
| [Paket doğrulama](docs/RELEASE.md) | Paket dosyalarını kaynakla karşılaştırırken |
| [Katkıda bulunma](CONTRIBUTING.md) | Sorun bildirirken veya değişiklik gönderirken |
| [Güvenlik](SECURITY.md) | Kurulumun güvenlik değişikliklerini öğrenirken |

## Sorun bildirme

Sürümü, kart modelini, macOS sürümünü, monitörleri ve bağlantıları yazarak bir issue açın ve **RDNA4 Report** uygulamasının ZIP dosyasını ekleyin. [Bildirim formu](https://github.com/ekremx25/9070XT-9060XT-Hackintosh-macOS/issues/new/choose) · [Katkıda bulunma](CONTRIBUTING.md)

## Emeği geçenler

Bu çalışma Navi48 / Cobalt64 temelleri, RDNA4FB (Sunneva N. Mariu), Mesa RADV, NullMoth Systems değişiklikleriyle metal2vulkan (Anees Iqbal), AMD'nin Linux amdgpu kodu ve firmware'i, Lilu, OpenCore, AMFIAnchor (acidanthera, b00t0x) ve rcodesign (Gregory Szorc) üzerine kurulmuştur.

AV1/VP9 ayrıştırıcısı, eklenti yapısı ve YouTube betiği DrogaBox ile Izzy'nin çalışmasından yararlanır. [vcn-video-decoders](https://github.com/wh0ami7/vcn-video-decoders) · [MIT bildirimi](LICENSES/vcn-video-decoders-MIT-LICENSE.txt)

#17–#23 ve kurtarma bağımlılıkları için **Zephyr-Lyu**'ya, #16 ve önceki ETS2/sensör katkıları için **moka12579**'a teşekkürler. Test ve yardımları için **Roigo** ve **moka6483**'e, donanım raporu gönderen herkese ayrıca teşekkür ederiz.

## Lisans

Projenin kendi kodu MIT lisansını kullanır. Diğer projelerden gelen bileşenler LGPL-3.0-or-later, BSD-3-Clause, MIT ve AMD firmware koşulları dahil kendi lisanslarını korur. Bildirimleri ve lisans metinleri depoda bulunur. [Proje lisansı](LICENSE) · [Üçüncü taraf bileşenler](THIRD-PARTY.md) · [Lisans metinleri](LICENSES/)

## Projeyi destekleyin

Bu proje işinize yarıyorsa küçük bir bağış benim için çok anlamlı olur. Yeni yılı ailemle geçirmek için uçak bileti almak istiyorum. Teşekkür ederim! 🙂

- **PayPal:** [$5](https://paypal.me/EdenEko/5USD) · [$10](https://paypal.me/EdenEko/10USD) · [$15](https://paypal.me/EdenEko/15USD) · [$20](https://paypal.me/EdenEko/20USD) · [istediğiniz tutar](https://paypal.me/EdenEko)
- **USDT (TRC20 / Tron):** `TNgv4mS487ehi96rg5TF5Lgij9fbtASXMM` (yalnızca TRC20 ağı)
- **YouTube:** [LinuxLifeX](https://www.youtube.com/@LinuxLifeX)
