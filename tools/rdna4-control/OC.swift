// OC.swift - the Overclocking page: the card's readings, then Default's settings or those of a profile.
// What the page offers, its names and their order are those of LACT's OC page (github.com/ilya-zlobintsev/LACT, the Linux GPU control application, MIT); it is
// written anew for this driver, none of LACT's code is used. The ranges are the card's own limits and the driver's bounds.
// The sliders change nothing by themselves: Apply in the left column saves the page (Views.swift). Only the busy boost of Default is taken at once.
import SwiftUI
import Charts
import AppKit

struct OCView: View {
    @EnvironmentObject var m: Model
    @EnvironmentObject var p: ProfileModel
    var body: some View {
        VStack(alignment: .leading, spacing: 22) {
            Readings()
            if m.charts { history }
            if !m.tune.known {
                Label(T("The settings need RDNA4 kernel driver 0.1.202 or newer (installed: {0}).", m.kernelVersion), systemImage: "info.circle").foregroundStyle(.secondary)
            } else if let x = p.shownProfile { ProfileSettings(profile: x) } else { DefaultSettings() }
        }
        .onAppear {
            m.statsWanted.insert("page")
            Task { @MainActor in NSApp.keyWindow?.makeFirstResponder(nil) }      // the page opens without a number box ready to be typed over
        }
        .onDisappear { m.statsWanted.remove("page") }
    }
    private var history: some View {
        Part(T("Last {0} minutes", m.historySeconds / 60)) {
            VStack(alignment: .leading, spacing: 8) {
                Chart {
                    ForEach(PowerPoint.all(m.power)) { p in
                        LineMark(x: .value("Time", p.time), y: .value("Value", p.value), series: .value("Series", p.series))
                            .foregroundStyle(by: .value("Series", p.series))
                    }
                }
                .chartForegroundStyleScale(["Power (W)": Color.orange, "Hot spot (°C)": Color.red, "Core clock (MHz ÷ 10)": Look.blue])
                .frame(height: 190)
                Text(T("The last {0} minutes in which this page was open. Leave it open while you play and look at it afterwards.", m.historySeconds / 60)).small()
            }.padding(14).cardBack()
        }
    }
}

// ---------------- the card's readings ----------------
struct Readings: View {
    @EnvironmentObject var m: Model
    @EnvironmentObject var p: ProfileModel
    var body: some View {
        VStack(alignment: .leading, spacing: 10) {
            texts
            levels
            if let s = m.stats, !s.ok { Label(T("Clock, voltage and watts: {0}.", T(s.status)), systemImage: "info.circle").font(.system(size: 12)).foregroundStyle(Look.amber) }
        }
    }
    private var texts: some View {
        let s = m.stats
        let volts = s?.millivolts.map { String(format: "%.3f V", Double($0) / 1000) }
        let held = s.map { $0.throttling.isEmpty ? ($0.ok ? T("No") : "–") : $0.throttling.joined(separator: ", ") }
        return TwoColumns {
            Cell(name: T("GPU Voltage"), value: volts ?? "–")
            Cell(name: T("Temperature"), value: temperatures)
            Cell(name: T("GPU Core Clock (Target)"), value: Self.text(s?.targetMHz, "MHz"))
            Cell(name: T("Throttling"), value: held ?? "–")
        }
    }
    private var levels: some View {
        let s = m.stats, limit = powerLimit
        let watts: String = s?.watts.map { limit > 0 ? "\($0)/\(limit) W" : "\($0) W" } ?? "–"
        let vram: String = s?.vramUsed.map { String(format: "%.1f GB", $0 / 1073741824) } ?? "–"
        let topMemory = m.tune.memStock > 0 ? 2 * (m.tune.memStock + m.tune.inForce.memUp) : 2518
        return TwoColumns {
            Level(T("GPU Core Clock"), Self.text(s?.coreMHz, "MHz"), Self.number(s?.coreMHz), of: 3400)
            Level(T("VRAM Clock"), Self.text(s?.memMHz, "MHz"), Self.number(s?.memMHz), of: Double(topMemory))
            Level(T("GPU Usage"), Self.text(s?.usage, "%"), Self.number(s?.usage), of: 100)
            Level(T("VRAM Usage"), vram, s?.vramUsed, of: s?.vramTotal ?? 0)
            Level(T("Power Usage"), watts, Self.number(s?.watts), of: Double(limit))
            Level(T("Fan Speed"), Self.text(m.fan, "rpm"), Self.number(m.fan), of: 4000)
        }
    }
    static func text(_ v: Int?, _ unit: String) -> String { v.map { "\($0) \(unit)" } ?? "–" }
    static func number(_ v: Int?) -> Double? { v.map { Double($0) } }
    /// An app's profile can have its own limit.
    private var powerLimit: Int { m.tune.watts * (p.running?.percent ?? (100 - m.tune.inForce.pptCut)) / 100 }
    private var temperatures: String {
        var out: [String] = []
        if let v = m.stats?.edge { out.append(T("edge {0} °C", v)) }
        if let v = m.stats?.hotspot ?? m.hotspot { out.append(T("hot spot {0} °C", v)) }
        if let v = m.stats?.memory { out.append("VRAM \(v) °C") }
        return out.isEmpty ? "–" : out.joined(separator: ", ")
    }
}

// ---------------- Default's settings ----------------
struct DefaultSettings: View {
    @EnvironmentObject var m: Model
    @EnvironmentObject var p: ProfileModel
    var body: some View {
        let t = m.tune
        VStack(alignment: .leading, spacing: 22) {
            TuneNotices()
            power(t)
            performance(t)
            clocks(t)
        }
    }
    private func power(_ t: TuneState) -> some View {
        Part(T("Power Usage Limit")) {
            Button(T("Reset")) { m.editTune.pptCut = 0 }.disabled(m.editTune.pptCut == 0)
        } content: {
            Rows {
                SettingRow(name: T("Power limit (%)"), note: Self.watts(t, 100 - m.editTune.pptCut),
                           value: Binding(get: { 100 - m.editTune.pptCut }, set: { m.editTune.pptCut = 100 - $0 }), range: (100 - t.maxCut)...(100 + t.pptUp))
            }
        }
    }
    /// "243/334 W": this setting and the most the card allows.
    static func watts(_ t: TuneState, _ percent: Int) -> String { t.watts > 0 ? "\(t.watts * percent / 100)/\(t.watts * (100 + t.pptUp) / 100) W" : "" }

    private func performance(_ t: TuneState) -> some View {
        Part(T("Performance")) {
            Rows {
                HStack(spacing: 16) {
                    RowName(name: T("Mode"), note: modeNote(t))
                    Segments(Tune.presets.map { $0.name }, on: Tune.presets.firstIndex { isMode($0.tune, t) }) { choose($0, t) }
                }.rowSpace()
                RowLine()
                HStack(spacing: 16) {
                    RowName(name: T("Busy boost"), note: BoostWords.note(m.boostSaved))
                    Segments(BoostWords.order.map { $0.name }, on: BoostWords.order.firstIndex(of: m.boostSaved)) { i in
                        let mode = BoostWords.order[i]
                        if mode != m.boostSaved { m.saveBoost(mode) }
                    }.disabled(m.busy)
                }.rowSpace().help(BoostWords.long)
                if m.boostWaits || p.quickBoost != nil { RowLine(); boostNotice }
                if p.supported { RowLine(); BoostApps() }
            }
        }
    }
    private var boostNotice: some View {
        HStack(spacing: 10) {
            if p.quickBoost != nil {
                Text(T("The menu bar has chosen the busy boost: this row and the apps below wait.")).font(.system(size: 12)).foregroundStyle(Look.amber)
                Spacer()
                Button(T("Use this page")) { p.setQuickBoost(nil) }
            } else {
                Text(T("Saved elsewhere (Terminal) and not in force yet")).font(.system(size: 12)).foregroundStyle(Look.amber)
                Spacer()
                Button(T("Apply now")) { m.saveBoost(m.boostSaved) }.disabled(m.busy)
            }
        }.rowSpace()
    }
    private func clocks(_ t: TuneState) -> some View {
        Part(T("Clockspeed and Voltage"), note: T("Wrong values can break the picture or freeze the Mac: go in small steps. They take effect after a restart.")) {
            Button(T("Reset")) { m.editTune = Tune(pptCut: m.editTune.pptCut); m.editGfxMin = nil }.buttonStyle(SoftButton(kind: .danger))
                .disabled(m.editTune == Tune(pptCut: m.editTune.pptCut) && m.editGfxMin == nil)
        } content: {
            Rows {
                if !p.edited.isEmpty { StartRow(); RowLine() }
                LowestRow(note: m.editGfxMin == nil ? T("off") : "", value: Binding(get: { m.editGfxMin ?? Model.gfxFloor.lowerBound }, set: { v in m.editGfxMin = v <= Model.gfxFloor.lowerBound ? nil : v }))
                RowLine()
                CardRows(Binding(get: { m.editTune.card }, set: { v in m.editTune = m.editTune.with(v) }), note: "")
            }
            if let other = m.editStart.flatMap({ id in p.edited.first { $0.id == id } }) { WaitingLine(name: other.name) }
            TuneLine()
        }
    }

    // ---- modes: a click sets the sliders, Apply saves them ----
    private func fitted(_ x: Tune, _ t: TuneState) -> Tune {
        Tune(uvMv: min(x.uvMv, t.maxUv), pptCut: max(min(x.pptCut, t.maxCut), -t.pptUp), clkCut: max(min(x.clkCut, t.maxClk), -t.clkUp))
    }
    private func isMode(_ x: Tune, _ t: TuneState) -> Bool {
        var now = m.editTune
        if !x.isStock { now.memUp = 0 }
        return fitted(x, t) == now
    }
    private func choose(_ i: Int, _ t: TuneState) {
        var next = fitted(Tune.presets[i].tune, t)
        if !next.isStock { next.memUp = m.editTune.memUp }      // a mode does not touch the VRAM clock, Stock does
        m.editTune = next
    }
    private func modeNote(_ t: TuneState) -> String { Tune.presets.contains { isMode($0.tune, t) } ? m.editTune.text : T("Your own values") }
}

struct TuneNotices: View {
    @EnvironmentObject var m: Model
    var body: some View {
        let t = m.tune
        if t.held {
            Label(T("The settings below are switched off for safety: the Mac did not end its last session with them normally (freeze, forced power-off, power cut), or the card did not take them. Choose smaller values and apply them again."), systemImage: "exclamationmark.triangle")
                .foregroundStyle(.orange).fixedSize(horizontal: false, vertical: true)
        } else if !t.status.isEmpty {
            Label(T("The saved setting is not in force: {0}.", t.status), systemImage: "exclamationmark.triangle").foregroundStyle(.orange)
        } else if t.memoryMissed {
            Text(T("The card did not reach the VRAM clock of this start: this session has no high refresh rate, the next start uses stock values.")).foregroundStyle(.orange)
        }
    }
}
/// What the card takes only while it starts: a set of Default's or of a profile's own.
struct CardRows: View {
    @EnvironmentObject var m: Model
    @Binding var own: CardSet
    let note: String
    init(_ own: Binding<CardSet>, note: String) { _own = own; self.note = note }
    var body: some View {
        let t = m.tune
        VStack(alignment: .leading, spacing: 0) {
            SettingRow(name: T("Maximum GPU Clock Offset (MHz)"), note: note, value: Binding(get: { -own.clkCut }, set: { v in own.clkCut = -v }), range: -t.maxClk...t.clkUp)
            RowLine()
            memory(t)
            RowLine()
            SettingRow(name: T("GPU voltage offset (mV)"), note: note, value: Binding(get: { -own.uvMv }, set: { v in own.uvMv = -v }), range: -t.maxUv...0)
        }
    }
    private func memory(_ t: TuneState) -> some View {      // the firmware counts in halves of what is shown
        SettingRow(name: T("Maximum VRAM Clock (MHz)"), note: note, value: Binding(get: { 2 * (t.memStock + own.memUp) }, set: { v in own.memUp = v / 2 - t.memStock }),
                   range: (2 * t.memStock)...(2 * (t.memStock + t.memRoom)), step: 2)
    }
}
/// The lower end of the range stands for "no lowest clock".
struct LowestRow: View {
    let note: String
    @Binding var value: Int
    init(note: String, value: Binding<Int>) { self.note = note; _value = value }
    var body: some View {
        SettingRow(name: T("Minimum GPU Clock (MHz)"), note: note, value: $value, range: Model.gfxFloor, step: 10)
            .help(T("The GPU clock never drops below this value: short jobs such as opening / closing windows start more smoothly; idle power rises a little. The driver allows 300–2000 MHz."))
    }
}
/// The profile whose voltage, clock offset and VRAM clock the card gets at the next start.
struct StartRow: View {
    @EnvironmentObject var m: Model
    @EnvironmentObject var p: ProfileModel
    var body: some View {
        let on = m.editStart.flatMap { id in p.edited.firstIndex { $0.id == id } }.map { $0 + 1 } ?? 0
        HStack(spacing: 16) {
            RowName(name: T("Loaded at the next start"), note: T("voltage, VRAM and clock offset of this profile"))
            if p.edited.count <= 4 {
                Segments([T("Default")] + p.edited.map { $0.name }, on: on) { i in m.editStart = i == 0 ? nil : p.edited[i - 1].id }
            } else {
                Picker("", selection: Binding(get: { on }, set: { i in m.editStart = i == 0 ? nil : p.edited[i - 1].id })) {
                    Text(T("Default")).tag(0)
                    ForEach(p.edited.indices, id: \.self) { i in Text(p.edited[i].name).tag(i + 1) }
                }.labelsHidden().frame(maxWidth: 300)
                Spacer(minLength: 0)
            }
        }.rowSpace()
    }
}
struct WaitingLine: View {
    let name: String
    var body: some View {
        Text(T("The values of this page wait: at the next start the card loads those of {0}.", name)).font(.system(size: 13)).foregroundStyle(Look.amber)
    }
}
/// The same line on every page: what is in the card, and whose values come next.
struct TuneLine: View {
    @EnvironmentObject var m: Model
    @EnvironmentObject var p: ProfileModel
    var body: some View {
        let next = m.startID.flatMap { id in p.saved.first { $0.id == id }?.name } ?? T("Default")
        Text(T("In the card now: {0} · at the next start: {1} (of {2})", m.tune.inForce.text, m.tuneSaved.text, next)).small().textSelection(.enabled)
            .help(T("The ranges end where the card's own limits end; its voltage cannot be raised. If the Mac freezes, hold the power button: the next start uses the stock values by itself."))
    }
}

enum BoostWords {
    static let order: [BoostMode] = [.off, .smart, .always]
    static func note(_ x: BoostMode) -> String { x == .off ? T("Coolest, scores and FPS are lower") : x == .smart ? T("Games and heavy apps only") : T("Every app; hotter even with a video") }
    static var long: String { T("While an app keeps the GPU busy the card does not drop into its rest state, so short jobs start at full clock. Smart (needs kernel driver 0.1.195 or newer): games and heavy apps only; browsers, video and windows leave the card to rest. Always: every app, highest clock, but even browser video takes the card to ~120-135 W and 64-68 °C. Off: coolest; scores and FPS are lower.") }
}

// ---------------- a profile ----------------
/// Power limit, busy boost and the two clocks change with the profile; voltage, clock offset and VRAM clock are kept here for a start.
struct ProfileSettings: View {
    @EnvironmentObject var m: Model
    @EnvironmentObject var p: ProfileModel
    @ObservedObject private var installed = InstalledApps.shared      // the pictures come with the list
    let profile: AppProfile
    @State private var choosing = false
    init(profile: AppProfile) { self.profile = profile }

    var body: some View {
        VStack(alignment: .leading, spacing: 22) {
            power
            performance
            clocks
            start
            apps
        }
    }
    private var power: some View {
        let percent = profile.percent ?? (100 - m.tuneSaved.pptCut)
        let watts = DefaultSettings.watts(m.tune, percent)
        return Part(T("Power Usage Limit")) {
            Button(T("As Default")) { p.change(profile.id) { $0.percent = nil } }.disabled(profile.percent == nil)
        } content: {
            Rows {
                SettingRow(name: T("Power limit (%)"), note: profile.percent == nil ? T("As Default") + " · " + watts : watts,
                           value: Binding(get: { percent }, set: { v in p.change(profile.id) { $0.percent = v } }), range: AppProfile.percents)
            }
        }
    }
    private var performance: some View {
        let modes: [Int?] = [nil, BoostMode.off.rawValue, BoostMode.smart.rawValue, BoostMode.always.rawValue]      // BoostWords.order
        let own = profile.boost.flatMap { BoostMode(rawValue: $0) }
        return Part(T("Performance")) {
            Rows {
                HStack(spacing: 16) {
                    RowName(name: T("Busy boost"), note: BoostWords.note(own ?? m.boostSaved))
                    Segments([T("As Default")] + BoostWords.order.map { $0.name }, on: modes.firstIndex { $0 == profile.boost }) { i in p.change(profile.id) { $0.boost = modes[i] } }
                }.rowSpace().help(BoostWords.long)
            }
        }
    }
    /// Taken at once with the profile.
    private var clocks: some View {
        Part(T("Clockspeed")) {
            Button(T("Reset")) { p.change(profile.id) { $0.maxMHz = nil; $0.minMHz = nil } }.disabled(profile.maxMHz == nil && profile.minMHz == nil)
        } content: {
            Rows {
                highest
                RowLine()
                lowest
            }
            if let top = profile.maxMHz, floor > top {
                Text(T("The minimum GPU clock is higher: with this profile the card runs at up to {0} MHz.", floor)).font(.system(size: 13)).foregroundStyle(Look.amber)
            }
        }
    }
    private var floor: Int { (AppProfile.floors ? profile.minMHz : nil) ?? m.gfxMinSaved ?? 0 }
    private var highest: some View {
        SettingRow(name: T("Maximum GPU Clock (MHz)"), note: profile.maxMHz == nil ? T("No limit") : T("this profile, changes with it"),
                   value: Binding(get: { profile.maxMHz ?? AppProfile.clocks.upperBound }, set: { v in p.change(profile.id) { $0.maxMHz = v } }), range: AppProfile.clocks)
    }
    private var lowest: some View {
        let lower = Model.gfxFloor.lowerBound
        let note = !AppProfile.floors ? T("of its own from kernel driver 0.1.206 on") : profile.minMHz == nil ? T("As Default") : profile.minMHz == 0 ? T("off") : T("this profile, changes with it")
        return LowestRow(note: note, value: Binding(get: { max(floor, lower) }, set: { v in p.change(profile.id) { $0.minMHz = v <= lower ? 0 : v } })).disabled(!AppProfile.floors)
    }
    /// Kept in the profile, loaded at a start.
    private var start: some View {
        Part(T("Voltage and VRAM"), note: T("Every profile keeps its own values. The card takes them only while the Mac starts, so one profile's are loaded then: choose which. Go in small steps, wrong values can freeze the Mac.")) {
            Button(T("As Default")) { p.change(profile.id) { $0.card = nil } }.disabled(profile.card == nil)
        } content: {
            if m.startID == profile.id { TuneNotices() }
            Rows {
                StartRow()
                RowLine()
                CardRows(Binding(get: { profile.card ?? m.tuneDefault.card }, set: { v in p.change(profile.id) { $0.card = v } }), note: profile.card == nil ? T("As Default") : "")
            }
            if profile.card != nil, m.editStart != profile.id { WaitingLine(name: p.edited.first { $0.id == m.editStart }?.name ?? T("Default")) }
            TuneLine()
        }
    }
    private var apps: some View {
        let front = profile.rules.filter { $0.kind == .front }.count
        let mixed = front != 0 && front != profile.rules.count
        return Part(T("Apps")) {
            Button { choosing = true } label: { Label(T("Add an app"), systemImage: "plus") }
                .popover(isPresented: $choosing, arrowEdge: .bottom) { AppPicker { n in choosing = false; p.addApp(profile.id, n) } }
            Button(T("Browse…")) { if let n = AppPicker.choose() { p.addApp(profile.id, n) } }
            Button(T("Edit Rules…")) { p.dialog = .rules(profile.id) }
        } content: {
            VStack(alignment: .leading, spacing: 8) {
                if profile.rules.isEmpty { Text(T("No app yet: add the games that start this profile.")).foregroundStyle(.orange).padding(6) }
                else {
                    LazyVGrid(columns: [GridItem(.adaptive(minimum: 170), spacing: 4)], alignment: .leading, spacing: 2) {
                        ForEach(profile.rules) { r in AppChip(rule: r, mixed: mixed) { p.removeRule(profile.id, r.id) } }
                    }
                }
            }.padding(8).frame(maxWidth: .infinity, alignment: .leading).cardBack()
            if !p.autoSwitch { Text(T("Switch automatically is off (Profile menu): apps do not start profiles.")).font(.system(size: 12)).foregroundStyle(Look.amber) }
            else if !profile.rules.isEmpty { Text(when(front)).small() }
        }
    }
    private func when(_ front: Int) -> String {
        if front == profile.rules.count { return T("The profile is in force while one of these apps is in front.") }
        return front == 0 ? T("The profile is in force while one of these apps runs.") : T("The profile is in force while one of these apps runs; those with a window sign must be in front.")
    }
}

struct AppChip: View {
    let rule: ProfileRule
    let mixed: Bool
    let remove: () -> Void
    @State private var over = false
    init(rule: ProfileRule, mixed: Bool, remove: @escaping () -> Void) { self.rule = rule; self.mixed = mixed; self.remove = remove }
    var body: some View {
        HStack(spacing: 8) {
            Image(nsImage: AppIcon.of(rule.name)).resizable().frame(width: 22, height: 22)
            Text(rule.name.isEmpty ? T("(no name)") : rule.name).font(.system(size: 13)).lineLimit(1)
            if mixed, rule.kind == .front { Image(systemName: "macwindow").font(.caption2).foregroundStyle(.secondary) }
            Spacer(minLength: 0)
            Button(action: remove) { Image(systemName: "xmark").font(.system(size: 10, weight: .bold)).padding(5).contentShape(Rectangle()) }
                .buttonStyle(.plain).foregroundStyle(.secondary).help(T("Remove this app"))
        }
        .padding(.horizontal, 8).frame(height: 36)
        .background(RoundedRectangle(cornerRadius: 8).fill(Color.white.opacity(over ? 0.07 : 0)))
        .onHover { over = $0 }
        .help(rule.kind == .front ? T("while it is in front") : T("while it runs"))
    }
}

/// The picture of an app, by the name the rules use.
@MainActor enum AppIcon {
    private static var known: [String: NSImage] = [:]
    static func of(_ name: String) -> NSImage {
        if let i = known[name] { return i }
        var path = NSWorkspace.shared.runningApplications.first { $0.bundleURL?.deletingPathExtension().lastPathComponent == name }?.bundleURL?.path
        if path == nil { path = InstalledApps.shared.entries.first { $0.name == name }?.path }
        if path == nil { path = ["/System/Applications/", "/Applications/", "/System/Applications/Utilities/", "/System/Library/CoreServices/"].map { $0 + name + ".app" }.first { FileManager.default.fileExists(atPath: $0) } }
        guard let path else { return NSImage(systemSymbolName: "app.dashed", accessibilityDescription: nil) ?? NSImage() }
        let i = NSWorkspace.shared.icon(forFile: path)
        known[name] = i
        return i
    }
}
