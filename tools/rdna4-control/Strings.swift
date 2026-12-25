// Strings.swift - the app's texts in Turkish, Japanese and Simplified Chinese beside the English ones.
// One line per text:  English|Turkish|Japanese|Chinese ; {0}, {1} = values, ⏎ = a new line. An empty or missing translation shows the English text.
// Checked by tools/rdna4-control/check-strings.py (every text the code asks for is here, and the values match).
import SwiftUI

enum AppLanguage: String, CaseIterable, Identifiable {
    case en, tr, ja, zh
    var id: String { rawValue }
    var title: String { self == .en ? "English" : self == .tr ? "Türkçe" : self == .ja ? "日本語" : "简体中文" }

    /// What was chosen in the menu bar panel; nil = the language of macOS.
    static var chosen: AppLanguage? {
        get { UserDefaults.standard.string(forKey: "language").flatMap { AppLanguage(rawValue: $0) } }
        set { UserDefaults.standard.set(newValue?.rawValue, forKey: "language"); now = newValue ?? system }
    }
    private(set) static var now: AppLanguage = chosen ?? system
    private static var system: AppLanguage {
        for code in Locale.preferredLanguages { if let l = AppLanguage(rawValue: String(code.prefix(2))) { return l } }
        return .en
    }
}

/// The text in the app's language, with its values.
func T(_ en: String, _ values: Any...) -> String {
    var s = en
    if AppLanguage.now != .en, let row = Strings.table[en.replacingOccurrences(of: "\n", with: "⏎")] {
        let t = row[AppLanguage.now == .tr ? 0 : AppLanguage.now == .ja ? 1 : 2]
        if !t.isEmpty { s = t.replacingOccurrences(of: "⏎", with: "\n") }
    }
    for (i, v) in values.enumerated() { s = s.replacingOccurrences(of: "{\(i)}", with: "\(v)") }
    return s
}

struct LanguagePicker: View {
    @EnvironmentObject var m: Model
    var body: some View {
        Picker(selection: $m.language) {
            Text(T("System")).tag(AppLanguage?.none)
            ForEach(AppLanguage.allCases) { Text($0.title).tag(AppLanguage?.some($0)) }
        } label: { Image(systemName: "globe") }.pickerStyle(.menu).fixedSize().controlSize(.small).help(T("Language"))
    }
}

enum Strings {
    static let table: [String: [String]] = {
        var out: [String: [String]] = [:]
        for line in rows.split(separator: "\n") {
            let p = line.split(separator: "|", omittingEmptySubsequences: false).map { String($0) }
            if p.count == 4 { out[p[0]] = [p[1], p[2], p[3]] }
        }
        return out
    }()
    private static let rows = #"""
Monitor|İzleme|モニター|监视
Fan|Fan|ファン|风扇
Performance|Performans|パフォーマンス|性能
OC|OC|OC|超频
Video|Video|ビデオ|视频
Waiting for a restart: {0}|Yeniden başlatma bekliyor: {0}|再起動待ち: {0}|等待重启：{0}
Restart…|Yeniden başlat…|再起動…|重新启动…
Restart the Mac now?|Mac şimdi yeniden başlatılsın mı?|今すぐ Mac を再起動しますか？|现在重新启动 Mac 吗？
Restart|Yeniden başlat|再起動|重新启动
Cancel|Vazgeç|キャンセル|取消
Save your open documents. Saved settings take effect at startup.|Açık belgelerinizi kaydedin. Kayıtlı ayarlar açılışta devreye girer.|開いている書類を保存してください。保存した設定は起動時に有効になります。|请先保存打开的文稿。已保存的设置在启动时生效。
Hot spot|Hot spot|ホットスポット|热点温度
Busy boost|Busy boost|ビジーブースト|忙时加速
Last {0} minutes|Son {0} dakika|直近 {0} 分|最近 {0} 分钟
Driver|Sürücü|ドライバー|驱动
Kernel driver|Çekirdek sürücüsü|カーネルドライバー|内核驱动
Metal driver|Metal sürücüsü|Metal ドライバー|Metal 驱动
Idle fix|Boşta dinlenme|アイドル修正|空闲修复
GPU clock floor|GPU hız tabanı|GPU クロック下限|GPU 频率下限
Fan (driver report)|Fan (sürücü bilgisi)|ファン（ドライバー報告）|风扇（驱动报告）
Hot spot = the hottest point of the GPU die (not VRAM). Read once a second from the card's own sensor; it puts no load on the GPU.|Hot spot = GPU yongasının en sıcak noktası (VRAM değil). Kartın kendi algılayıcısından saniyede bir okunur, karta yük bindirmez.|ホットスポット = GPU ダイの最も熱い点（VRAM ではありません）。カード自身のセンサーから毎秒 1 回読み取り、GPU に負荷はかかりません。|热点温度 = GPU 芯片最热的点（不是显存）。每秒从显卡自带传感器读取一次，不会给 GPU 增加负载。
the card's own speed|kartın kendi hızı|カード本来の速度|显卡自带转速
, Zero RPM on|, Zero RPM açık|、Zero RPM オン|，Zero RPM 开
, Zero RPM off|, Zero RPM kapalı|、Zero RPM オフ|，Zero RPM 关
In force now: {0}|Şu an geçerli: {0}|現在有効: {0}|当前生效：{0}
The fan settings are the same in every profile.|Fan ayarları her profilde aynıdır.|ファン設定はすべてのプロファイルで共通です。|风扇设置在所有配置文件中相同。
Fan mode:|Fan modu:|ファンモード:|风扇模式：
Fan mode|Fan modu|ファンモード|风扇模式
Default (card)|Varsayılan (kart)|標準（カード）|默认（显卡）
Curve|Eğri|カーブ|曲线
Zero RPM|Zero RPM|Zero RPM|Zero RPM
On: the fans stand still while the card is cool, as the factory setting does. Off: they always turn.|Açık: kart serinken fanlar durur (fabrika ayarı). Kapalı: fanlar hep döner.|オン: カードが冷えている間はファンが停止します（工場出荷時の設定）。オフ: 常に回転します。|开：显卡温度低时风扇停转（出厂设置）。关：风扇始终转动。
The card's own fan profile, as it came from the factory.|Kartın fabrikadan gelen kendi fan profili.|工場出荷時のカード本来のファンプロファイルです。|显卡出厂自带的风扇配置。
The card's firmware sets the fan speed by itself. With Zero RPM on, the fans stand still while the card is cool and start when it gets warm: 0 rpm on the desktop is normal then.|Fan hızını kartın kendi yazılımı ayarlar. Zero RPM açıkken kart serinse fanlar durur, ısınınca başlar: masaüstünde 0 rpm normaldir.|ファン速度はカードのファームウェアが自動で決めます。Zero RPM がオンのときは、冷えている間は停止し、温まると回り始めます。デスクトップで 0 rpm になるのは正常です。|风扇转速由显卡固件自动控制。开启 Zero RPM 时，温度低则停转，变热后开始转动：桌面下显示 0 rpm 属正常。
Curves:|Eğriler:|カーブ:|曲线：
now {0} °C|şimdi {0} °C|現在 {0} °C|当前 {0} °C
Drag the points or set them one by one below. Blue = new curve, grey dashed = the one in force now.|Noktaları sürükleyin ya da aşağıdan tek tek ayarlayın. Mavi = yeni eğri, gri kesikli = şu an geçerli olan.|点をドラッグするか、下で 1 つずつ設定します。青 = 新しいカーブ、灰色の破線 = 現在有効なカーブ。|拖动各点，或在下方逐个设置。蓝色 = 新曲线，灰色虚线 = 当前生效的曲线。
Point {0}|Nokta {0}|ポイント {0}|点 {0}
The curve meets the driver's rules.|Eğri sürücünün kurallarına uygun.|カーブはドライバーの条件を満たしています。|曲线符合驱动的规则。
Save curve|Eğriyi kaydet|カーブを保存|保存曲线
While an app keeps the GPU busy the card does not drop into its rest state, so short jobs start at full clock. Smart (needs kernel driver 0.1.195 or newer): games and heavy apps only; browsers, video and windows leave the card to rest. Always: every app, highest clock, but even browser video takes the card to ~120-135 W and 64-68 °C. Off: coolest; scores and FPS are lower.|Bir uygulama GPU'yu meşgul ederken kart dinlenme durumuna geçmez, kısa işler tam hızda başlar. Akıllı (çekirdek sürücüsü 0.1.195 ya da yenisi): yalnız oyunlar ve ağır programlar; tarayıcı, video ve pencerelerde kart dinlenir. Hep: her uygulama, en yüksek hız; ama tarayıcı videosu bile kartı ~120-135 W ve 64-68 °C'ye çıkarır. Kapalı: en serin; puanlar ve FPS daha düşük.|アプリが GPU を使い続けている間、カードを休止状態に入れず、短い処理もフルクロックで始めます。スマート（カーネルドライバー 0.1.195 以降）: ゲームと重いアプリのみ。ブラウザー、ビデオ、ウインドウではカードを休ませます。常時: すべてのアプリで最高クロックですが、ブラウザーのビデオでも約 120〜135 W、64〜68 °C になります。オフ: 最も低温ですが、スコアと FPS は下がります。|当应用持续占用 GPU 时，显卡不会进入休息状态，短任务也能以全速开始。智能（需内核驱动 0.1.195 或更新）：仅对游戏和重负载应用；浏览器、视频和窗口仍让显卡休息。始终：所有应用都用最高频率，但浏览器视频也会让显卡达到约 120–135 W、64–68 °C。关闭：温度最低，但跑分和帧率较低。
Now: {0} · saved: {1}|Şu an: {0} · kayıtlı: {1}|現在: {0} · 保存済み: {1}|当前：{0} · 已保存：{1}
Use a floor|Taban kullan|下限を使う|使用下限
off|kapalı|オフ|关
The GPU clock never drops below this value: short jobs such as opening / closing windows start more smoothly; idle power rises a little. The driver allows 300–2000 MHz.|GPU hızı bu değerin altına inmez: pencere açma/kapama gibi kısa işler daha akıcı başlar, boştaki güç biraz artar. Sürücü 300–2000 MHz'e izin verir.|GPU クロックがこの値を下回らなくなります。ウインドウの開閉などの短い処理が滑らかになりますが、アイドル時の電力は少し増えます。設定範囲は 300〜2000 MHz です。|GPU 频率不会低于此值：打开/关闭窗口等短任务更流畅，空闲功耗略有增加。驱动允许 300–2000 MHz。
Save|Kaydet|保存|保存
The busy boost changes at once, the clock floor after a restart.|Busy boost anında, hız tabanı yeniden başlatınca değişir.|ビジーブーストはすぐに、クロック下限は再起動後に変わります。|忙时加速立即生效，频率下限在重启后生效。
Both take effect after a restart.|İkisi de yeniden başlatınca devreye girer.|どちらも再起動後に有効になります。|两者都在重启后生效。
The settings need RDNA4 kernel driver 0.1.202 or newer (installed: {0}).|Bu ayarlar RDNA4 çekirdek sürücüsü 0.1.202 ya da yenisini ister (kurulu: {0}).|これらの設定には RDNA4 カーネルドライバー 0.1.202 以降が必要です（インストール済み: {0}）。|这些设置需要 RDNA4 内核驱动 0.1.202 或更新版本（已安装：{0}）。
Default|Varsayılan|デフォルト|默认
not supported by this card|bu kart desteklemiyor|このカードは非対応です|此显卡不支持
Mode:|Mod:|モード:|模式：
Mode|Mod|モード|模式
Busy boost:|Busy boost:|ビジーブースト:|忙时加速：
Apply now|Şimdi uygula|今すぐ適用|立即应用
Saved elsewhere (Terminal) and not in force yet|Başka yerden (Terminal) kaydedilmiş, henüz devrede değil|別の場所（ターミナル）で保存され、まだ有効になっていません|已在别处（终端）保存，尚未生效
The menu bar has chosen the busy boost: this row and the apps below wait.|Busy boost menü çubuğundan seçildi: bu satır ve aşağıdaki uygulamalar bekliyor.|ビジーブーストはメニューバーで選ばれています。この行と下のアプリの設定は待機中です。|忙时加速已在菜单栏中选定：此行和下方应用的设置暂不生效。
Use this page|Bu sayfayı kullan|このページの設定を使う|使用本页设置
Clockspeed and Voltage|Hız ve voltaj|クロックと電圧|频率与电压
Warning: values above stock make the card hotter, and they, like too low a voltage, can break the picture, close a game or freeze the Mac. Every card is different: small steps.|Uyarı: fabrika üstü değerler kartı daha çok ısıtır; bunlar da, çok düşük voltaj da görüntüyü bozabilir, oyunu kapatabilir ya da Mac'i dondurabilir. Her kart farklıdır: küçük adımlarla ilerleyin.|警告: 標準を超える値はカードの温度を上げます。また、低すぎる電圧と同様に、画面の乱れ、ゲームの終了、Mac のフリーズを起こすことがあります。カードごとに差があるため、少しずつ変えてください。|警告：高于默认的数值会让显卡更热；与电压过低一样，可能导致画面异常、游戏退出或 Mac 死机。每张显卡都不同，请小幅调整。
The card did not reach the VRAM clock of this start: this session has no high refresh rate, the next start uses stock values.|Kart bu açılışın VRAM hızına çıkamadı: bu oturumda yüksek yenileme hızı yok, sonraki açılış fabrika değerlerini kullanır.|カードは今回の VRAM クロックに達しませんでした。このセッションでは高リフレッシュレートを使えず、次回の起動では標準値を使います。|显卡未达到本次启动设定的显存频率：本次会话没有高刷新率，下次启动将使用默认值。
Reset|Sıfırla|リセット|重置
In force: {0} · saved: {1}|Geçerli: {0} · kayıtlı: {1}|有効: {0} · 保存済み: {1}|生效：{0} · 已保存：{1}
Revert|Geri al|元に戻す|还原
Save {0}?|{0} kaydedilsin mi?|{0} を保存しますか？|保存 {0}？
Save it|Kaydet|保存する|保存
This is a big step. The picture can break or the Mac can freeze; save your open documents first. After a freeze the next start uses the stock values.|Bu büyük bir adım. Görüntü bozulabilir ya da Mac donabilir; önce açık belgelerinizi kaydedin. Donarsa sonraki açılış fabrika değerlerini kullanır.|変更幅が大きすぎる可能性があります。画面が乱れたり Mac がフリーズしたりすることがあるため、先に書類を保存してください。フリーズした場合、次回の起動では標準値を使います。|这是较大的调整。画面可能异常或 Mac 可能死机；请先保存打开的文稿。死机后，下次启动将使用默认值。
Saved now, in force after a restart: the card takes these settings only while it starts, before the displays run at their high rates.|Şimdi kaydedilir, yeniden başlatınca devreye girer: kart bu ayarları yalnız açılışta, ekranlar yüksek hıza çıkmadan önce alır.|今保存し、再起動後に有効になります。カードがこれらの設定を受け付けるのは、ディスプレイが高リフレッシュレートになる前の起動時だけです。|现在保存，重启后生效：显卡只在启动时、显示器进入高刷新率之前接受这些设置。
 The ranges end where the card's own limits end; its voltage cannot be raised. If the Mac freezes, hold the power button: the next start uses the stock values by itself.| Aralıklar kartın kendi sınırlarında biter; voltaj yükseltilemez. Mac donarsa güç düğmesini basılı tutun: sonraki açılış kendiliğinden fabrika değerlerini kullanır.| 範囲はカード自身の上限までで、電圧は上げられません。Mac がフリーズしたら電源ボタンを長押ししてください。次回の起動では自動的に標準値を使います。| 范围以显卡自身限制为界，电压无法提高。如果 Mac 死机，请按住电源键：下次启动会自动使用默认值。
Statistics|Değerler|統計|统计
Throttling:|Kısma:|スロットリング:|降频：
Clock, voltage and watts: {0}.|Hız, voltaj ve güç: {0}.|クロック、電圧、電力: {0}。|频率、电压和功耗：{0}。
Hide historical charts|Geçmiş grafiğini gizle|履歴グラフを隠す|隐藏历史图表
Show historical charts|Geçmiş grafiğini göster|履歴グラフを表示|显示历史图表
The last {0} minutes in which this page was open. Leave it open while you play and look at it afterwards.|Bu sayfanın açık olduğu son {0} dakika. Oynarken açık bırakıp sonra bakabilirsiniz.|このページを開いていた直近 {0} 分間です。プレイ中は開いたままにして、後で確認してください。|此页面打开期间的最近 {0} 分钟。游戏时保持打开，之后再查看。
The settings below are switched off for safety: the Mac did not end its last session with them normally (freeze, forced power-off, power cut), or the card did not take them. Choose smaller values and apply them again.|Aşağıdaki ayarlar güvenlik için kapatıldı: Mac bu ayarlarla son oturumu normal bitirmedi (donma, zorla kapatma, elektrik kesintisi) ya da kart onları almadı. Daha küçük değerler seçip yeniden kaydedin.|以下の設定は安全のためオフになっています。前回のセッションが正常に終了しなかった（フリーズ、強制終了、停電）か、カードが受け付けませんでした。小さめの値を選んでもう一度保存してください。|出于安全，以下设置已关闭：上次使用这些设置时 Mac 未正常结束会话（死机、强制关机、断电），或显卡未接受。请选择较小的数值并重新保存。
The saved setting is not in force: {0}.|Kayıtlı ayar devrede değil: {0}.|保存した設定は有効ではありません: {0}。|已保存的设置未生效：{0}。
not supported by this card or driver|bu kart ya da sürücü desteklemiyor|このカードまたはドライバーは非対応です|此显卡或驱动不支持
Your own values: {0}.|Kendi değerleriniz: {0}.|カスタム値: {0}。|自定义数值：{0}。
Off|Kapalı|オフ|关闭
Smart|Akıllı|スマート|智能
Always|Hep|常時|始终
Auto|Otomatik|自動|自动
stock|fabrika ayarı|標準|默认值
power {0} %|güç {0} %|電力 {0} %|功耗 {0} %
clock {0} MHz|hız {0} MHz|クロック {0} MHz|频率 {0} MHz
Stock|Fabrika|標準|默认
Eco|Eko|エコ|节能
Medium|Orta|中間|中等
Mild|Hafif|控えめ|轻度
Turbo|Turbo|ターボ|增强
The card's own voltage, power limit and clocks.|Kartın kendi voltajı, güç sınırı ve hızları.|カード本来の電圧、電力制限、クロックです。|显卡自带的电压、功耗限制和频率。
−50 mV, power −15 %. Clearly less power and noise, a few FPS less in heavy games.|−50 mV, güç −15 %. Belirgin biçimde daha az güç ve ses, ağır oyunlarda birkaç FPS daha az.|−50 mV、電力 −15 %。消費電力と騒音がはっきり減り、重いゲームで数 FPS 下がります。|−50 mV，功耗 −15 %。功耗和噪音明显降低，大型游戏少几帧。
−50 mV, power −5 %. Cooler; test it with your heaviest game for an hour.|−50 mV, güç −5 %. Daha serin; en ağır oyununuzla bir saat deneyin.|−50 mV、電力 −5 %。温度が下がります。最も重いゲームで 1 時間試してください。|−50 mV，功耗 −5 %。更凉；请用最吃性能的游戏测试一小时。
−30 mV. Start here: most cards should run it.|−30 mV. Buradan başlayın: çoğu kart bunu kaldırır.|−30 mV。まずはここから。多くのカードで動作するはずです。|−30 mV。从这里开始：大多数显卡应能运行。
−30 mV, power +10 %, clock +100 MHz. More FPS where the power limit holds the card back; hotter and louder.|−30 mV, güç +10 %, hız +100 MHz. Güç sınırının kartı tuttuğu yerde daha çok FPS; daha sıcak ve gürültülü.|−30 mV、電力 +10 %、クロック +100 MHz。電力制限で抑えられている場面で FPS が上がりますが、温度と騒音も増えます。|−30 mV，功耗 +10 %，频率 +100 MHz。在受功耗限制时帧率更高；更热、更吵。
Quiet|Sessiz|静音|安静
Balanced|Dengeli|バランス|均衡
Cool|Serin|冷却重視|低温
Old quiet curve: fan at most 60 % (~2400 rpm). Can go above 90 °C in games.|Eski sessiz eğri: fan en çok 60 % (~2400 rpm). Oyunlarda 90 °C'yi geçebilir.|以前の静音カーブ: ファンは最大 60 %（約 2400 rpm）。ゲーム中に 90 °C を超えることがあります。|旧的安静曲线：风扇最高 60 %（约 2400 rpm）。游戏中可能超过 90 °C。
Quiet on the desktop, the fan speeds up above 84 °C. Recommended.|Masaüstünde sessiz, 84 °C üstünde fan hızlanır. Önerilen.|デスクトップでは静かで、84 °C を超えるとファンが速くなります。おすすめです。|桌面下安静，超过 84 °C 时风扇加速。推荐。
The card stays cool, more fan noise.|Kart serin kalır, fan sesi artar.|カードを低温に保ちますが、ファンの音は大きくなります。|显卡保持低温，风扇噪音更大。
The curve must have exactly 5 points.|Eğride tam 5 nokta olmalı.|カーブにはちょうど 5 つの点が必要です。|曲线必须正好有 5 个点。
Point {0}: temperature must be between {1} and {2} °C.|Nokta {0}: sıcaklık {1} ile {2} °C arasında olmalı.|ポイント {0}: 温度は {1}〜{2} °C の範囲にしてください。|点 {0}：温度必须在 {1} 到 {2} °C 之间。
Point {0}: fan must be between {1} and {2} %.|Nokta {0}: fan {1} ile {2} % arasında olmalı.|ポイント {0}: ファンは {1}〜{2} % の範囲にしてください。|点 {0}：风扇必须在 {1} 到 {2} % 之间。
Point {0}: temperature must be higher than the previous point.|Nokta {0}: sıcaklık önceki noktadan yüksek olmalı.|ポイント {0}: 温度は前の点より高くしてください。|点 {0}：温度必须高于上一个点。
Point {0}: fan cannot be lower than the previous point.|Nokta {0}: fan önceki noktadan düşük olamaz.|ポイント {0}: ファンは前の点より低くできません。|点 {0}：风扇不能低于上一个点。
The last point must be at least 50 % (driver safety rule).|Son nokta en az 50 % olmalı (sürücünün güvenlik kuralı).|最後の点は 50 % 以上にしてください（ドライバーの安全規則）。|最后一个点至少为 50 %（驱动安全规则）。
The last point can be at most 95 °C (driver safety rule).|Son nokta en çok 95 °C olabilir (sürücünün güvenlik kuralı).|最後の点は 95 °C 以下にしてください（ドライバーの安全規則）。|最后一个点最高为 95 °C（驱动安全规则）。
A process is running|Bir program çalışıyor|プロセスが実行中|进程正在运行
An app is in front|Bir uygulama önde|アプリが最前面|应用位于最前
New profile|Yeni profil|新規プロファイル|新配置文件
RDNA4 Control will save the settings profiles.|RDNA4 Control ayar profillerini kaydedecek.|RDNA4 Control が設定プロファイルを保存します。|RDNA4 Control 将保存设置配置文件。
Cancelled, nothing changed.|Vazgeçildi, hiçbir şey değişmedi.|キャンセルしました。何も変更されていません。|已取消，未做任何更改。
Could not save: {0}|Kaydedilemedi: {0}|保存できませんでした: {0}|无法保存：{0}
Saved.|Kaydedildi.|保存しました。|已保存。
The values are saved, but the names and rules could not be written.|Değerler kaydedildi, ama adlar ve kurallar yazılamadı.|値は保存しましたが、名前とルールを書き込めませんでした。|数值已保存，但名称和规则未能写入。
Could not write the file: {0}|Dosya yazılamadı: {0}|ファイルを書き込めませんでした: {0}|无法写入文件：{0}
This file is not a profile of RDNA4 Control.|Bu dosya bir RDNA4 Control profili değil.|このファイルは RDNA4 Control のプロファイルではありません。|此文件不是 RDNA4 Control 的配置文件。
macOS did not change the login item: {0}|macOS açılış öğesini değiştirmedi: {0}|macOS がログイン項目を変更できませんでした: {0}|macOS 未更改登录项：{0}
Profile|Profil|プロファイル|配置文件
Save profiles|Profilleri kaydet|プロファイルを保存|保存配置文件
Save a power limit above 100 %?|100 % üstünde güç sınırı kaydedilsin mi?|100 % を超える電力制限を保存しますか？|保存高于 100 % 的功耗限制吗？
The card gets hotter and louder in that profile. It stays inside the card's own limits.|Kart bu profilde daha çok ısınır ve ses çıkarır. Kartın kendi sınırları içinde kalır.|このプロファイルではカードの温度と騒音が上がりますが、カード自身の上限内です。|此配置文件会让显卡更热、更吵，但仍在显卡自身限制内。
In force: {0} ({1})|Geçerli: {0} ({1})|有効: {0}（{1}）|生效：{0}（{1}）
In force: Default, busy boost {0} for a running app|Geçerli: Varsayılan, çalışan uygulama için Busy boost: {0}|有効: デフォルト、実行中のアプリ用ビジーブースト: {0}|生效：默认，运行中的应用使用忙时加速：{0}
In force: Default, busy boost {0} from the menu bar|Geçerli: Varsayılan, menü çubuğundan Busy boost: {0}|有効: デフォルト、メニューバーで選んだビジーブースト: {0}|生效：默认，菜单栏选定忙时加速：{0}
In force: Default|Geçerli: Varsayılan|有効: デフォルト|生效：默认
Default: {0}|Varsayılan: {0}|デフォルト: {0}|默认：{0}
power limit {0} W|güç sınırı {0} W|電力制限 {0} W|功耗限制 {0} W
waiting: the video engine is in use|bekliyor: video oynatılıyor|待機中: ビデオエンジンを使用中|等待中：视频引擎正在使用
waiting: the displays are still starting|bekliyor: ekranlar henüz açılıyor|待機中: ディスプレイの起動中|等待中：显示器仍在启动
waiting: the card is not ready|bekliyor: kart hazır değil|待機中: カードの準備ができていません|等待中：显卡尚未就绪
waiting: the card is busy (video, a display change)|bekliyor: kart meşgul (video ya da ekran değişikliği)|待機中: カードが使用中（ビデオ、ディスプレイの変更）|等待中：显卡忙（视频或显示器更改）
Settings Profile|Ayar profili|設定プロファイル|设置配置文件
Switch automatically|Kendiliğinden geçiş yap|自動で切り替える|自动切换
Add new profile|Yeni profil ekle|新規プロファイルを追加|添加新配置文件
Import profile from file|Dosyadan profil al|ファイルからプロファイルを読み込む|从文件导入配置文件
Open RDNA4 Control at login|RDNA4 Control açılışta çalışsın|ログイン時に RDNA4 Control を開く|登录时打开 RDNA4 Control
Profiles switch only while RDNA4 Control runs. Opened at login it shows in the menu bar only.|Profiller yalnız RDNA4 Control çalışırken değişir. Açılışta yalnız menü çubuğunda görünür.|プロファイルの切り替えは RDNA4 Control の実行中だけ機能します。ログイン時に開いた場合はメニューバーにのみ表示されます。|只有 RDNA4 Control 运行时才会切换配置文件。登录时打开则仅显示在菜单栏。
Unnamed|Adsız|名称未設定|未命名
Rename Profile|Profili yeniden adlandır|プロファイル名を変更|重命名配置文件
Edit Rules|Kuralları düzenle|ルールを編集|编辑规则
Move up|Yukarı taşı|上へ移動|上移
Move down|Aşağı taşı|下へ移動|下移
Export to File|Dosyaya kaydet|ファイルに書き出す|导出到文件
Delete Profile|Profili sil|プロファイルを削除|删除配置文件
For apps:|Uygulamalar:|アプリ別:|按应用：
Remove this app|Bu uygulamayı kaldır|このアプリを削除|移除此应用
Add an app|Uygulama ekle|アプリを追加|添加应用
An app here has its own busy boost while it runs, without a profile.|Buradaki uygulama, profil olmadan, çalışırken kendi Busy boost modunu kullanır.|ここに追加したアプリは、プロファイルなしで実行中だけ独自のビジーブーストを使います。|此处的应用无需配置文件，运行时使用自己的忙时加速。
In force while the app runs; a profile's own busy boost comes first.|Uygulama çalışırken geçerli; profilin kendi Busy boost'u önce gelir.|アプリの実行中に有効です。プロファイル側のビジーブーストが優先されます。|应用运行时生效；配置文件自身的忙时加速优先。
Search|Ara|検索|搜索
Running now|Şu an çalışanlar|実行中|正在运行
On this Mac|Bu Mac'te|この Mac 上|此 Mac 上
Browse…|Göz at…|参照…|浏览…
Create Profile|Profil oluştur|プロファイルを作成|创建配置文件
Name|Ad|名前|名称
Copy settings from:|Ayarları kopyala:|設定のコピー元:|复制设置自：
Create|Oluştur|作成|创建
Rename|Yeniden adlandır|名称変更|重命名
Activate profile '{0}' when:|'{0}' profili şu durumda devreye girsin:|プロファイル「{0}」を有効にする条件:|在以下情况激活配置文件“{0}”：
Any of the following rules are matched|Aşağıdaki kurallardan biri uyarsa|次のルールのいずれかに一致|符合以下任一规则
All of the following rules are matched|Aşağıdaki kuralların hepsi uyarsa|次のルールすべてに一致|符合以下所有规则
Profile Rules|Profil kuralları|プロファイルのルール|配置文件规则
Add a rule|Kural ekle|ルールを追加|添加规则
No rule yet: this profile never starts by itself.|Henüz kural yok: bu profil kendiliğinden başlamaz.|ルールがありません。このプロファイルは自動では有効になりません。|尚无规则：此配置文件不会自动启用。
The rules are matched now.|Kurallar şu an uyuyor.|現在ルールに一致しています。|当前符合规则。
The rules are not matched now.|Kurallar şu an uymuyor.|現在ルールに一致していません。|当前不符合规则。
Automatic profile switching is currently disabled.|Kendiliğinden geçiş şu an kapalı.|プロファイルの自動切り替えは現在オフです。|自动切换配置文件当前已关闭。
Remove Rule|Kuralı kaldır|ルールを削除|移除规则
Process Name:|Program adı:|プロセス名:|进程名称：
Choose from the apps on this Mac|Bu Mac'teki uygulamalardan seç|この Mac のアプリから選ぶ|从此 Mac 上的应用中选择
Arguments Contain:|Parametre içersin:|引数に含む:|参数包含：
As Default|Varsayılan gibi|デフォルトと同じ|同默认
The power limit of the Default profile.|Varsayılan profilin güç sınırı.|デフォルトプロファイルの電力制限です。|默认配置文件的功耗限制。
The coolest and quietest: a few FPS less in heavy games.|En serin ve sessiz: ağır oyunlarda birkaç FPS daha az.|最も低温で静かです。重いゲームで数 FPS 下がります。|最凉、最安静：大型游戏少几帧。
Cooler, hardly any FPS less.|Daha serin, FPS kaybı çok az.|温度が下がり、FPS はほとんど変わりません。|更凉，帧率几乎不变。
The card's own power limit.|Kartın kendi güç sınırı.|カード本来の電力制限です。|显卡自带的功耗限制。
The most the card allows: more FPS where the power limit holds it back, hotter and louder.|Kartın izin verdiği en yüksek değer: güç sınırının tuttuğu yerde daha çok FPS, daha sıcak ve gürültülü.|カードが許す最大値です。電力制限で抑えられている場面で FPS が上がりますが、温度と騒音も増えます。|显卡允许的最大值：受功耗限制时帧率更高，更热、更吵。
Apps|Uygulamalar|アプリ|应用
No app yet: add the games that start this profile.|Henüz uygulama yok: bu profili başlatacak oyunları ekleyin.|アプリがありません。このプロファイルを有効にするゲームを追加してください。|尚无应用：请添加用于启用此配置文件的游戏。
(no name)|(adsız)|（名称なし）|（无名称）
while it is in front|öndeyken|最前面にある間|位于最前时
while it runs|çalışırken|実行中|运行时
Edit Rules…|Kuralları düzenle…|ルールを編集…|编辑规则…
Switch automatically is off (Profile menu): apps do not start profiles.|Kendiliğinden geçiş kapalı (Profil menüsü): uygulamalar profil başlatmaz.|自動切り替えがオフです（プロファイルメニュー）。アプリでプロファイルは有効になりません。|自动切换已关闭（配置文件菜单）：应用不会启用配置文件。
No limit|Sınırsız|制限なし|无限制
{0} · saved: {1}|{0} · kayıtlı: {1}|{0} · 保存済み: {1}|{0} · 已保存：{1}
In force now|Şu an geçerli|現在有効|当前生效
Not in force now|Şu an geçerli değil|現在は無効|当前未生效
not yet|henüz değil|まだ|尚未
GPU clock up to {0} MHz|GPU hızı en çok {0} MHz|GPU クロック最大 {0} MHz|GPU 频率最高 {0} MHz
busy boost {0}|Busy boost: {0}|ビジーブースト: {0}|忙时加速：{0}
as Default|Varsayılan gibi|デフォルトと同じ|同默认
Open at login|Açılışta çalışsın|ログイン時に開く|登录时打开
Open window|Pencereyi aç|ウインドウを開く|打开窗口
Quit|Çık|終了|退出
Power|Güç|電力|功耗
GPU|GPU|GPU|GPU
Clock|Hız|クロック|频率
VRAM|VRAM|VRAM|显存
Automatic|Otomatik|自動|自动
by app|uygulamaya göre|アプリ別|按应用
Add ready-made modes: {0}|Hazır modları ekle: {0}|既成のモードを追加: {0}|添加预设模式：{0}
changes after a restart|yeniden başlatınca değişir|再起動後に変わります|重启后生效
Own|Özel|カスタム|自定义
Zero RPM (the fans stop while the card is cool)|Zero RPM (kart serinken fanlar durur)|Zero RPM（冷えている間はファン停止）|Zero RPM（低温时风扇停转）
Save your open documents first.|Önce açık belgelerinizi kaydedin.|先に書類を保存してください。|请先保存打开的文稿。
Restart now|Şimdi başlat|今すぐ再起動|立即重启
now: {0}|şu an: {0}|現在: {0}|当前：{0}
Language|Dil|言語|语言
System|Sistem|システム|跟随系统
off (the card stays at full clock on the desktop too)|kapalı (kart masaüstünde de tam hızda kalır)|オフ（デスクトップでもフルクロックのまま）|关（桌面下显卡也保持全速）
on (the card rests when idle)|açık (kart boştayken dinlenir)|オン（アイドル時はカードが休止）|开（空闲时显卡休息）
Fan curve|Fan eğrisi|ファンカーブ|风扇曲线
OC settings|OC ayarları|OC 設定|超频设置
OC settings ({0})|OC ayarları ({0})|OC 設定（{0}）|超频设置（{0}）
RDNA4 Control will apply and save: {0}.|RDNA4 Control uygulayıp kaydedecek: {0}.|RDNA4 Control が適用して保存します: {0}。|RDNA4 Control 将应用并保存：{0}。
RDNA4 Control will save: {0} (takes effect after a restart).|RDNA4 Control kaydedecek: {0} (yeniden başlatınca devreye girer).|RDNA4 Control が保存します: {0}（再起動後に有効）。|RDNA4 Control 将保存：{0}（重启后生效）。
{0} saved. It takes effect after a restart.|{0}: kaydedildi. Yeniden başlatınca devreye girer.|{0}: 保存しました。再起動後に有効になります。|{0}：已保存。重启后生效。
{0}: applying…|{0}: uygulanıyor…|{0}: 適用中…|{0}：正在应用…
{0} saved. The driver did not answer yet; it takes effect after a restart at the latest.|{0}: kaydedildi. Sürücü henüz yanıt vermedi; en geç yeniden başlatınca devreye girer.|{0}: 保存しました。ドライバーの応答がまだありませんが、遅くとも再起動後に有効になります。|{0}：已保存。驱动尚未响应；最迟在重启后生效。
{0}: saved. The running app keeps its own busy boost until it ends.|{0}: kaydedildi. Çalışan uygulama kapanana kadar kendi Busy boost'unu kullanır.|{0}: 保存しました。実行中のアプリは終了するまで独自のビジーブーストを使います。|{0}：已保存。正在运行的应用在结束前仍使用自己的忙时加速。
{0}: in force now, the VRAM clock after a restart.|{0}: şu an devrede, VRAM hızı yeniden başlatınca.|{0}: 有効になりました。VRAM クロックは再起動後です。|{0}：现已生效，显存频率在重启后生效。
{0}: in force now, and saved for every start.|{0}: şu an devrede ve her açılış için kaydedildi.|{0}: 有効になりました。今後の起動用にも保存しました。|{0}：现已生效，并为每次启动保存。
{0} saved. The card is busy (a video is playing or a display changes): it is applied by itself as soon as the card is free.|{0}: kaydedildi. Kart meşgul (video oynuyor ya da ekran değişiyor): kart boşalınca kendiliğinden uygulanır.|{0}: 保存しました。カードが使用中です（ビデオの再生またはディスプレイの変更）。空き次第、自動で適用されます。|{0}：已保存。显卡忙（正在播放视频或更改显示器）：空闲后会自动应用。
{0} saved. With a raised VRAM clock it takes effect after a restart.|{0}: kaydedildi. VRAM hızı yükseltilmişken yeniden başlatınca devreye girer.|{0}: 保存しました。VRAM クロックを上げている場合は再起動後に有効になります。|{0}：已保存。显存频率已提高时，重启后生效。
{0} saved. The card stayed busy: it takes effect after a restart.|{0}: kaydedildi. Kart meşgul kaldı: yeniden başlatınca devreye girer.|{0}: 保存しました。カードが使用中のままだったため、再起動後に有効になります。|{0}：已保存。显卡一直忙：重启后生效。
{0} was not applied: {1}.|{0}: uygulanmadı: {1}.|{0}: 適用されませんでした: {1}。|{0}：未应用：{1}。
RDNA4 Control will turn Safari's GPU path on.|RDNA4 Control, Safari'de ekran kartını açacak.|RDNA4 Control が Safari の GPU 使用をオンにします。|RDNA4 Control 将开启 Safari 的显卡加速。
RDNA4 Control will turn Safari's GPU path off.|RDNA4 Control, Safari'de ekran kartını kapatacak.|RDNA4 Control が Safari の GPU 使用をオフにします。|RDNA4 Control 将关闭 Safari 的显卡加速。
Could not change it: {0}|Değiştirilemedi: {0}|変更できませんでした: {0}|无法更改：{0}
Safari uses the card again. Quit Safari and open it again.|Safari yine kartı kullanıyor. Safari'yi kapatıp yeniden açın.|Safari が再びカードを使います。Safari を終了して開き直してください。|Safari 已重新使用显卡。请退出 Safari 后重新打开。
Turned on, but the link could not be made: see RDNA4 Report (safari.txt).|Açıldı, ama bağlantı yapılamadı: RDNA4 Report'a bakın (safari.txt).|オンにしましたが、リンクを作成できませんでした。RDNA4 Report（safari.txt）を確認してください。|已开启，但无法创建链接：请查看 RDNA4 Report（safari.txt）。
Safari draws and decodes video in software now. Quit Safari and open it again.|Safari artık yazılımla çiziyor ve video çözüyor. Safari'yi kapatıp yeniden açın.|Safari は描画とビデオのデコードをソフトウェアで行います。Safari を終了して開き直してください。|Safari 现在使用软件绘制和解码视频。请退出 Safari 后重新打开。
Default fan profile|Varsayılan fan profili|標準のファンプロファイル|默认风扇配置
The card's own fan speed|Kartın kendi fan hızı|カード本来のファン速度|显卡自带风扇转速
This curve does not fit the card's limits.|Bu eğri kartın sınırlarına uymuyor.|このカーブはカードの範囲に合いません。|此曲线不符合显卡限制。
Zero RPM on|Zero RPM açık|Zero RPM オン|Zero RPM 开
Zero RPM off|Zero RPM kapalı|Zero RPM オフ|Zero RPM 关
Busy boost ({0})|Busy boost ({0})|ビジーブースト（{0}）|忙时加速（{0}）
Stock voltage, power limit and clocks|Fabrika voltajı, güç sınırı ve hızlar|標準の電圧、電力制限、クロック|默认电压、功耗限制和频率
GPU clock floor ({0} MHz)|GPU hız tabanı ({0} MHz)|GPU クロック下限（{0} MHz）|GPU 频率下限（{0} MHz）
GPU clock floor (off)|GPU hız tabanı (kapalı)|GPU クロック下限（オフ）|GPU 频率下限（关）
AV1 / VP9 hardware decoding||AV1 / VP9 ハードウェアデコード|AV1 / VP9 硬件解码
Hardware AV1 (VideoToolbox)||ハードウェア AV1 (VideoToolbox)|硬件 AV1 (VideoToolbox)
yes||あり|有
no (AV1 videos are decoded on the CPU)||なし（AV1 ビデオは CPU でデコード）|无（AV1 视频由 CPU 解码）
AV1 plug-in||AV1 プラグイン|AV1 插件
Metal for Safari|Safari için Metal|Safari 用 Metal|Safari 的 Metal
on: ||オン: |开：
off: ||オフ: |关：
Video driver for Safari||Safari 用ビデオドライバー|Safari 的视频驱动
disabled (the AV1 plug-in can be installed)||無効（AV1 プラグインをインストールできます）|已停用（可安装 AV1 插件）
enabled (the system volume cannot be written: no AV1 plug-in; Safari still uses the card)||有効（システムボリュームに書き込めないため AV1 プラグインはなし。Safari はカードを使えます）|已启用（无法写入系统卷：无 AV1 插件；Safari 仍使用显卡）
Turn Safari's GPU path on||Safari の GPU 使用をオンにする|开启 Safari 的显卡加速
Turn Safari's GPU path off||Safari の GPU 使用をオフにする|关闭 Safari 的显卡加速
switched off by you||ユーザーがオフにしました|已由您关闭
AV1 on YouTube||YouTube の AV1|YouTube 上的 AV1
Optional: install the YouTube AV1 helper for Edge / Chrome||任意: Edge / Chrome 用 YouTube AV1 ヘルパーをインストール|可选：为 Edge / Chrome 安装 YouTube AV1 助手
Refresh||更新|刷新
Limits: at most 4096x2304; AV1 12-bit, 4:4:4 and superres, VP9 profile 1 / 3 and 12-bit are decoded on the CPU.||制限: 最大 4096x2304。AV1 の 12 ビット、4:4:4、superres と、VP9 のプロファイル 1 / 3 および 12 ビットは CPU でデコードします。|限制：最大 4096x2304；AV1 12 位、4:4:4 和 superres，以及 VP9 profile 1 / 3 和 12 位由 CPU 解码。
Metal driver for Safari||Safari 用 Metal ドライバー|Safari 的 Metal 驱动
Safari's path (rc7l): the driver also has a second name where Safari's GPU process may load code from (the same files, no copy, on the Data volume): Safari draws and decodes H.264 / HEVC on the card even with authenticated-root enabled. The AV1 plug-in lives on the system volume; the installer adds it (optional) only while authenticated-root is disabled. Otherwise AV1 is decoded on the CPU.||Safari での動作 (rc7l): ドライバーは、Safari の GPU プロセスがコードを読み込める場所に 2 つ目の名前でも置かれています（同じファイルで、コピーではなく、データボリューム上）。そのため authenticated-root が有効でも、Safari は描画と H.264 / HEVC のデコードをカードで行います。AV1 プラグインはシステムボリュームにあり、インストーラーは authenticated-root が無効のときだけ（任意で）追加します。ない場合、AV1 は CPU でデコードします。|Safari 的工作方式 (rc7l)：驱动在 Safari 的 GPU 进程可以加载代码的位置还有第二个名称（同一文件，非副本，位于数据卷）：即使启用了 authenticated-root，Safari 也用显卡绘制并解码 H.264 / HEVC。AV1 插件位于系统卷；安装程序仅在 authenticated-root 停用时（可选）添加它。否则 AV1 由 CPU 解码。
Safari: nothing to do. YouTube sends AV1 (or VP9) by itself; AV1, VP9 and H.264 / HEVC are decoded on the card.⏎Edge / Chrome: no extension is needed. YouTube picks the format (AV1 or VP9) and the card decodes both. The optional user script only makes YouTube send AV1 at the larger sizes too: install the Tampermonkey extension, open the extension page (Edge: edge://extensions, Chrome: chrome://extensions) -> Tampermonkey -> Details -> turn on "Allow user scripts", then press the button below and click Install on Tampermonkey's page.⏎YouTube live streams have no AV1; they stay VP9 (on the card too).⏎Check: right-click the video -> Stats for nerds -> the Codecs line shows av01 (or vp09).||Safari: 何もする必要はありません。YouTube が AV1（または VP9）を自動で送り、AV1、VP9、H.264 / HEVC はカードでデコードされます。⏎Edge / Chrome: 拡張機能は不要です。形式は YouTube が選び（AV1 または VP9）、どちらもカードでデコードされます。任意のユーザースクリプトは、大きいサイズでも YouTube に AV1 を送らせるためだけのものです。Tampermonkey 拡張機能をインストールし、拡張機能ページ（Edge: edge://extensions、Chrome: chrome://extensions）-> Tampermonkey -> 詳細 で "Allow user scripts" をオンにしてから、下のボタンを押し、Tampermonkey が開いたページで Install を押します。⏎YouTube のライブ配信に AV1 はなく、VP9 のままです（これもカードでデコード）。⏎確認方法: ビデオを右クリック -> Stats for nerds -> Codecs の行に av01（または vp09）。|Safari：无需任何操作。YouTube 会自动发送 AV1（或 VP9）；AV1、VP9 和 H.264 / HEVC 均由显卡解码。⏎Edge / Chrome：不需要扩展。格式由 YouTube 选择（AV1 或 VP9），显卡均可解码。可选的用户脚本只是让 YouTube 在较大尺寸下也发送 AV1：安装 Tampermonkey 扩展，打开扩展页面（Edge：edge://extensions，Chrome：chrome://extensions）-> Tampermonkey -> 详细信息，开启 "Allow user scripts"，然后点按下方按钮，并在 Tampermonkey 打开的页面中点按 Install。⏎YouTube 直播没有 AV1，保持 VP9（同样由显卡解码）。⏎检查方法：右键点按视频 -> Stats for nerds -> Codecs 一行显示 av01（或 vp09）。
Opens the script in the default browser (GitHub, tools/youtube-av1). The script, the AV1 parser and the plug-in structure come from github.com/wh0ami7/vcn-video-decoders (MIT, DrogaBox & Izzy).||既定のブラウザーでスクリプトを開きます（GitHub、tools/youtube-av1）。スクリプト、AV1 パーサー、プラグインの構造は github.com/wh0ami7/vcn-video-decoders（MIT、DrogaBox & Izzy）によるものです。|在默认浏览器中打开脚本（GitHub，tools/youtube-av1）。脚本、AV1 解析器和插件结构来自 github.com/wh0ami7/vcn-video-decoders（MIT，DrogaBox & Izzy）。
Menu bar|Üst menü|メニューバー|菜单栏
What the menu bar shows|Üst menüde ne görünsün|メニューバーに表示する項目|菜单栏显示的内容
Switch on what you want to see, drag the rows into your order and choose how each one looks.|Görmek istediklerinizi açın, satırları sürükleyerek sıralayın ve her birinin görünüşünü seçin.|表示したい項目をオンにし、行をドラッグして並べ替え、それぞれの見た目を選びます。|打开想看的项目，拖动各行调整顺序，并选择每一项的外观。
Preview:|Önizleme:|プレビュー:|预览：
Value|Yalnız değer|値のみ|仅数值
With name|Adıyla|名前付き|带名称
With symbol|Simgeyle|記号付き|带图标
Graph|Grafik|グラフ|图表
GPU usage|GPU kullanımı|GPU 使用率|GPU 使用率
GPU clock|GPU hızı|GPU クロック|GPU 频率
VRAM in use|Kullanılan VRAM|VRAM 使用量|已用显存
Hot spot + power (two lines)|Hot spot + güç (iki satır)|ホットスポット + 電力 (2 行)|热点温度 + 功耗（两行）
GPU usage + clock (two lines)|GPU kullanımı + hızı (iki satır)|GPU 使用率 + クロック (2 行)|GPU 使用率 + 频率（两行）
Power, clock, usage and VRAM are read from the card every 4 seconds while they stand in the menu bar. While a video plays the card may give no reading: a dash stands there then. The profile shows only while one is in force.|Güç, hız, kullanım ve VRAM üst menüde durdukça karttan 4 saniyede bir okunur. Video oynarken kart değer vermeyebilir: o zaman yerinde çizgi durur. Profil yalnız biri devredeyken görünür.|電力、クロック、使用率、VRAM は、メニューバーに表示している間、4 秒ごとにカードから読み取ります。ビデオの再生中はカードが値を返さないことがあり、その間は線を表示します。プロファイルは有効な間だけ表示されます。|功耗、频率、使用率和显存在菜单栏中显示时，每 4 秒从显卡读取一次。播放视频时显卡可能不提供读数，此时显示横线。仅当有配置文件生效时才显示配置文件。
Click a reading: it shows in the menu bar.|Bir değere tıklayın: üst menüde görünür.|値をクリックするとメニューバーに表示されます。|点按某个数值即可在菜单栏中显示。
Order and look…|Sıra ve görünüş…|順序と見た目…|顺序和外观…
Click: show it in the menu bar|Tıkla: üst menüde göster|クリック: メニューバーに表示|点按：在菜单栏中显示
Click: take it out of the menu bar|Tıkla: üst menüden kaldır|クリック: メニューバーから外す|点按：从菜单栏移除
no reading: the card is busy (video, a display change)|okunamıyor: kart meşgul (video ya da ekran değişimi)|読み取れません: カードが使用中です (ビデオまたは表示の変更)|无法读取：显卡正忙（视频或显示切换）
no reading: no DisplayPort monitor holds the card's clocks|okunamıyor: kartın hızlarını tutan bir DisplayPort ekranı yok|読み取れません: カードのクロックを保持する DisplayPort モニターがありません|无法读取：没有 DisplayPort 显示器保持显卡频率
no reading: the power firmware did not answer earlier in this session|okunamıyor: güç yazılımı bu oturumda daha önce yanıt vermedi|読み取れません: このセッションで電源ファームウェアが応答しませんでした|无法读取：电源固件在本次会话中曾未响应
Daily|Günlük|普段使い|日常
Add a profile for daily use|Günlük kullanım için profil ekle|普段使いのプロファイルを追加|添加日常使用的配置文件
While a browser or another everyday app is in front, the GPU stays at or below {0} MHz. Every other app gets your own settings.|Tarayıcı ya da başka bir günlük uygulama öndeyken GPU en çok {0} MHz'e çıkar. Diğer bütün uygulamalar kendi ayarınızı alır.|ブラウザーなど普段使いのアプリが手前にある間、GPU は {0} MHz 以下で動作します。ほかのアプリにはご自分の設定が使われます。|当浏览器或其他日常应用位于最前时，GPU 频率不超过 {0} MHz。其他应用均使用您自己的设置。
The profile changes as soon as the card is free. While a video plays it cannot change.|Profil, kart boşalır boşalmaz değişir. Video oynarken değişemez.|カードが空き次第、プロファイルが切り替わります。ビデオの再生中は切り替えられません。|显卡空闲后立即切换配置文件。播放视频时无法切换。
Power and performance|Güç ve performans|電力とパフォーマンス|功耗与性能
Power limit|Güç sınırı|電力制限|功耗上限
GPU voltage|GPU voltajı|GPU 電圧|GPU 电压
GPU clock, offset|GPU hızı, fark|GPU クロック (オフセット)|GPU 频率偏移
GPU clock, highest|GPU hızı, en çok|GPU クロック (上限)|GPU 最高频率
VRAM clock, highest|VRAM hızı, en çok|VRAM クロック (上限)|显存最高频率
VRAM clock|VRAM hızı|VRAM クロック|显存频率
target {0} MHz|hedef {0} MHz|目標 {0} MHz|目标 {0} MHz
limit {0} W|sınır {0} W|上限 {0} W|上限 {0} W
of {0} GB|toplam {0} GB|全 {0} GB|共 {0} GB
edge {0} °C|kenar {0} °C|エッジ {0} °C|边缘 {0} °C
The profile is in force while one of these apps is in front.|Profil, bu uygulamalardan biri öndeyken devrededir.|これらのアプリのいずれかが手前にある間、プロファイルが有効です。|当其中任一应用位于最前时，此配置文件生效。
The profile is in force while one of these apps runs.|Profil, bu uygulamalardan biri çalışırken devrededir.|これらのアプリのいずれかが実行中の間、プロファイルが有効です。|当其中任一应用运行时，此配置文件生效。
The profile is in force while one of these apps runs; those with a window sign must be in front.|Profil, bu uygulamalardan biri çalışırken devrededir; pencere işaretli olanların önde olması gerekir.|これらのアプリのいずれかが実行中の間、プロファイルが有効です。ウインドウの印があるものは手前にある必要があります。|当其中任一应用运行时，此配置文件生效；带窗口标记的应用必须位于最前。
Changes at once with the profile. At a lower clock the card lowers its voltage by itself.|Profille birlikte hemen değişir. Hız düşünce kart voltajını kendisi düşürür.|プロファイルと同時に変わります。クロックが下がると、カードは電圧も自動で下げます。|随配置文件立即更改。频率降低时显卡会自动降低电压。
The voltage is switched off for safety: see the Default profile.|Voltaj ayarı güvenlik için kapalı: Default profiline bakın.|電圧設定は安全のため無効です。デフォルトのプロファイルをご覧ください。|出于安全考虑，电压设置已关闭：请查看默认配置文件。
(all profiles)|(bütün profiller)|(すべてのプロファイル)|（所有配置文件）
One voltage for all profiles, in force after a restart: the card takes it only while it starts. Go down in steps of 5 to 10 mV; too low a value freezes a game or the Mac.|Bütün profillerde tek voltaj, yeniden başlatınca devreye girer: kart onu yalnız açılırken alır. 5-10 mV'luk adımlarla inin; çok düşük değer oyunu ya da Mac'i dondurur.|電圧はすべてのプロファイルで共通で、再起動後に有効になります。カードは起動時にしか受け付けません。5〜10 mV ずつ下げてください。低すぎるとゲームや Mac がフリーズします。|所有配置文件共用一个电压，重新启动后生效：显卡仅在启动时接受。请每次降低 5 至 10 mV；过低会导致游戏或 Mac 死机。
"""#
}
