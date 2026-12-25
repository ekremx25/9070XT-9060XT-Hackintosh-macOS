// OC.swift - the OC page: Default's settings and those of a profile, on the same cards.
// What the page offers and its order are those of LACT's OC page (github.com/ilya-zlobintsev/LACT, the Linux GPU control application, MIT); it is written
// anew for this driver, none of LACT's code is used. The ranges are the card's own limits and the driver's bounds.
import SwiftUI
import Charts
import AppKit

// ---------------- parts ----------------
extension View {
    /// The pages keep a width that reads well, in the middle; in a window as wide as a 4K screen the rest stays empty.
    func pageWidth() -> some View { frame(maxWidth: 900).frame(maxWidth: .infinity) }
}

struct Card<Content: View>: View {
    private let title: String, symbol: String, content: Content
    init(_ title: String, _ symbol: String, @ViewBuilder content: () -> Content) { self.title = title; self.symbol = symbol; self.content = content() }
    var body: some View {
        VStack(alignment: .leading, spacing: 14) {
            Label(title, systemImage: symbol).font(.headline)
            content
        }
        .padding(16).frame(maxWidth: .infinity, alignment: .leading)
        .background(RoundedRectangle(cornerRadius: 12).fill(Color.gray.opacity(0.07)))
        .overlay(RoundedRectangle(cornerRadius: 12).strokeBorder(Color.gray.opacity(0.18)))
    }
}

/// The number beside a slider: typed or stepped. Where a range ends at stock ("−120 ... 0"), "80" and "-80" mean the same.
struct NumberBox: View {
    @Binding var value: Int
    let range: ClosedRange<Int>, step: Int
    var body: some View {
        HStack(spacing: 4) {
            TextField("", value: Binding(get: { value }, set: { typed($0) }), format: .number.grouping(.never))
                .textFieldStyle(.plain).multilineTextAlignment(.trailing).monospacedDigit()
                .padding(.horizontal, 7).padding(.vertical, 4).frame(width: 64)
                .background(RoundedRectangle(cornerRadius: 6).fill(Color.gray.opacity(0.14)))
            Stepper("", value: Binding(get: { value }, set: { typed($0) }), in: range, step: step).labelsHidden()
        }
    }
    private func typed(_ n: Int) {
        let v = range.upperBound == 0 ? -abs(n) : n
        value = min(max(v, range.lowerBound), range.upperBound)
    }
}

/// One setting: its name and number on a line, the slider under it over the whole width, the ends of the range below.
struct SliderRow: View {
    let name: String
    var detail = ""
    let unit: String
    @Binding var value: Int
    let range: ClosedRange<Int>
    var step = 1
    var back: String? = nil            // the button that takes the setting back
    var backOff = false
    var goBack: () -> Void = {}

    var body: some View {
        VStack(alignment: .leading, spacing: 3) {
            HStack(spacing: 8) {
                Text(name)
                if !detail.isEmpty { Text(detail).foregroundStyle(.secondary).monospacedDigit() }
                Spacer(minLength: 8)
                if usable {
                    NumberBox(value: $value, range: range, step: step)
                    Text(unit).foregroundStyle(.secondary).frame(width: 32, alignment: .leading)
                    if let back { Button(back) { goBack() }.disabled(backOff) }
                } else { Text(T("not supported by this card or driver")).foregroundStyle(.secondary) }
            }
            if usable {
                Slider(value: Binding(get: { Double(value) }, set: { value = snapped($0) }), in: Double(range.lowerBound)...Double(range.upperBound))
                HStack {
                    Text("\(range.lowerBound)")
                    Spacer()
                    Text("\(range.upperBound)")
                }.font(.caption2).monospacedDigit().foregroundStyle(.secondary)
            }
        }
    }
    private var usable: Bool { range.upperBound - range.lowerBound >= step }
    /// To the next step counted from stock: 0, or the lower end of a range that starts at stock (the VRAM clock).
    private func snapped(_ v: Double) -> Int {
        let from = range.lowerBound > 0 ? range.lowerBound : 0
        let n = from + Int(((v - Double(from)) / Double(step)).rounded()) * step
        return min(max(n, range.lowerBound), range.upperBound)
    }
}

/// A choice in one line: its name, then the buttons.
struct ChoiceRow<Content: View>: View {
    private let name: String, content: Content
    init(_ name: String, @ViewBuilder content: () -> Content) { self.name = name; self.content = content() }
    var body: some View {
        HStack(spacing: 12) {
            Text(name).frame(width: 110, alignment: .leading)
            content
            Spacer(minLength: 0)
        }
    }
}

private struct Reading: View {
    let name: String, value: String
    var note = ""
    var tint = Color.primary
    var body: some View {
        VStack(alignment: .leading, spacing: 2) {
            Text(name).font(.caption).foregroundStyle(.secondary).lineLimit(1)
            Text(value).font(.system(size: 18, weight: .semibold, design: .rounded)).monospacedDigit().foregroundStyle(tint).lineLimit(1).minimumScaleFactor(0.7)
            Text(note.isEmpty ? " " : note).font(.caption2).foregroundStyle(.secondary).lineLimit(1).truncationMode(.tail)
        }
        .padding(.horizontal, 10).padding(.vertical, 8).frame(maxWidth: .infinity, alignment: .leading)
        .background(RoundedRectangle(cornerRadius: 8).fill(Color.gray.opacity(0.10)))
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

// ---------------- the page ----------------
struct OCView: View {
    @EnvironmentObject var m: Model
    @EnvironmentObject var p: ProfileModel
    @State private var charts = false
    @State private var confirmBold = false
    var body: some View {
        let t = m.tune
        VStack(spacing: 0) {
            ScrollView {
                VStack(alignment: .leading, spacing: 14) {
                    if let x = p.shownProfile, t.known {
                        ProfileCards(profile: x)
                    } else if t.known {
                        notices(t)
                        powerCard(t)
                        clockCard(t)
                    } else {
                        Label(T("The settings need RDNA4 kernel driver 0.1.202 or newer (installed: {0}).", m.kernelVersion), systemImage: "info.circle").foregroundStyle(.secondary)
                    }
                    readings
                }.padding(.vertical, 14).padding(.horizontal, 16).pageWidth()
            }
            if t.known {
                Divider()
                Group { if let x = p.shownProfile { ProfileButtons(profile: x) } else { buttons(t) } }
                    .padding(.vertical, 10).padding(.horizontal, 16).pageWidth()
            }
        }
        .onAppear {
            m.statsWanted.insert("page")
            Task { @MainActor in NSApp.keyWindow?.makeFirstResponder(nil) }      // the page opens without a number box ready to be typed over
        }
        .onDisappear { m.statsWanted.remove("page") }
    }

    // ---- Default's settings ----
    private func powerCard(_ t: TuneState) -> some View {
        Card(T("Power and performance"), "bolt") {
            ChoiceRow(T("Mode:")) {
                Picker(T("Mode"), selection: Binding(get: { Tune.presets.firstIndex { isMode($0.tune, t) } ?? -1 }, set: { choose($0, t) })) {
                    ForEach(Tune.presets.indices, id: \.self) { Text(Tune.presets[$0].name).tag($0) }
                }.pickerStyle(.segmented).labelsHidden().disabled(m.busy)
            }
            Text(modeNote(t)).font(.callout).foregroundStyle(.secondary)
            if t.maxCut > 0 {
                SliderRow(name: T("Power limit"), detail: powerText(t, m.editTune.pptCut), unit: "%", value: Binding(get: { 100 - m.editTune.pptCut }, set: { m.editTune.pptCut = 100 - $0 }),
                          range: (100 - t.maxCut)...(100 + t.pptUp), back: T("Default"), backOff: m.editTune.pptCut == 0, goBack: { m.editTune.pptCut = 0 })
            } else { Text(T("Power limit") + ": " + T("not supported by this card")).foregroundStyle(.secondary) }
            Divider()
            ChoiceRow(T("Busy boost:")) {
                Picker(T("Busy boost"), selection: Binding(get: { m.boostSaved }, set: { if $0 != m.boostSaved { m.saveBoost($0) } })) {
                    ForEach([BoostMode.off, .smart, .always]) { Text($0.name).tag($0) }
                }.pickerStyle(.segmented).labelsHidden().fixedSize().disabled(m.busy)
                if m.boostWaits { Button(T("Apply now")) { m.saveBoost(m.boostSaved) }.disabled(m.busy).help(T("Saved elsewhere (Terminal) and not in force yet")) }
            }
            if p.quickBoost != nil {
                HStack {
                    Text(T("The menu bar has chosen the busy boost: this row and the apps below wait.")).font(.caption).foregroundStyle(.orange)
                    Button(T("Use this page")) { p.setQuickBoost(nil) }
                }
            }
            if p.supported { BoostApps() }
        }
    }
    private func clockCard(_ t: TuneState) -> some View {
        Card(T("Clockspeed and Voltage"), "waveform.path.ecg") {
            SliderRow(name: T("GPU voltage"), unit: "mV", value: Binding(get: { -m.editTune.uvMv }, set: { m.editTune.uvMv = -$0 }), range: -t.maxUv...0,
                      back: T("Default"), backOff: m.editTune.uvMv == 0, goBack: { m.editTune.uvMv = 0 })
            SliderRow(name: T("GPU clock, offset"), unit: "MHz", value: Binding(get: { -m.editTune.clkCut }, set: { m.editTune.clkCut = -$0 }), range: -t.maxClk...t.clkUp,
                      back: T("Default"), backOff: m.editTune.clkCut == 0, goBack: { m.editTune.clkCut = 0 })
            SliderRow(name: T("VRAM clock, highest"), unit: "MHz", value: Binding(get: { 2 * (t.memStock + m.editTune.memUp) }, set: { m.editTune.memUp = $0 / 2 - t.memStock }),
                      range: 2 * t.memStock...2 * (t.memStock + t.memRoom), step: 2, back: T("Default"), backOff: m.editTune.memUp == 0, goBack: { m.editTune.memUp = 0 })      // the firmware counts in halves of what is shown
            if t.memoryMissed {
                Text(T("The card did not reach the VRAM clock of this start: this session has no high refresh rate, the next start uses stock values.")).font(.callout).foregroundStyle(.orange)
            }
            Text(T("Warning: values above stock make the card hotter, and they, like too low a voltage, can break the picture, close a game or freeze the Mac. Every card is different: small steps."))
                .font(.caption).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
            Text(T("Saved now, in force after a restart: the card takes these settings only while it starts, before the displays run at their high rates.") + T(" The ranges end where the card's own limits end; its voltage cannot be raised. If the Mac freezes, hold the power button: the next start uses the stock values by itself."))
                .font(.caption).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
        }
    }
    private func buttons(_ t: TuneState) -> some View {
        HStack(spacing: 10) {
            Button(T("Reset"), role: .destructive) { m.saveTune(Tune()) }.disabled(m.busy || (m.tuneSaved.isStock && t.inForce.isStock))
            Text(T("In force: {0} · saved: {1}", t.inForce.text, m.tuneSaved.text)).font(.caption).foregroundStyle(.secondary).lineLimit(2)
            Spacer()
            Button(T("Revert")) { m.editTune = m.tuneSaved }.disabled(m.editTune == m.tuneSaved)
            Button(T("Save")) { if m.isBold(m.editTune) { confirmBold = true } else { m.saveTune(m.editTune) } }.buttonStyle(.borderedProminent)      // no Return shortcut: Return ends the typing in a number box
                .disabled(m.busy || !t.allows(m.editTune) || (m.editTune == t.inForce && m.editTune == m.tuneSaved && t.status.isEmpty))
        }
        .confirmationDialog(T("Save {0}?", m.editTune.text), isPresented: $confirmBold) {
            Button(T("Save it"), role: .destructive) { m.saveTune(m.editTune) }
            Button(T("Cancel"), role: .cancel) {}
        } message: { Text(T("This is a big step. The picture can break or the Mac can freeze; save your open documents first. After a freeze the next start uses the stock values.")) }
    }
    @ViewBuilder private func notices(_ t: TuneState) -> some View {
        if t.held {
            Label(T("The settings below are switched off for safety: the Mac did not end its last session with them normally (freeze, forced power-off, power cut), or the card did not take them. Choose smaller values and apply them again."), systemImage: "exclamationmark.triangle")
                .foregroundStyle(.orange).fixedSize(horizontal: false, vertical: true)
        } else if !t.status.isEmpty {
            Label(T("The saved setting is not in force: {0}.", t.status), systemImage: "exclamationmark.triangle").foregroundStyle(.orange)
        }
    }

    // ---- readings ----
    private var readings: some View {
        let s = m.stats, limit = powerLimit
        let four = [GridItem](repeating: GridItem(.flexible(), spacing: 8), count: 4)
        return Card(T("Statistics"), "gauge.with.dots.needle.50percent") {
            LazyVGrid(columns: four, spacing: 8) {
                Reading(name: T("GPU clock"), value: ghz(s?.coreMHz), note: s?.targetMHz.map { T("target {0} MHz", $0) } ?? "")
                Reading(name: T("GPU voltage"), value: s?.millivolts.map { String(format: "%.3f V", Double($0) / 1000) } ?? "–")
                Reading(name: T("Power"), value: s?.watts.map { "\($0) W" } ?? "–", note: limit > 0 ? T("limit {0} W", limit) : "")
                Reading(name: T("GPU usage"), value: s?.usage.map { "\($0) %" } ?? "–")
                Reading(name: T("Hot spot"), value: (s?.hotspot ?? m.hotspot).map { "\($0) °C" } ?? "–", note: temperatures(s), tint: tempColor(s?.hotspot ?? m.hotspot))
                Reading(name: T("Fan"), value: m.fan.map { "\($0) rpm" } ?? "–")
                Reading(name: T("VRAM clock"), value: ghz(s?.memMHz))
                Reading(name: T("VRAM in use"), value: s?.vramUsed.map { String(format: "%.1f GB", $0 / 1073741824) } ?? "–", note: s?.vramTotal.map { T("of {0} GB", String(format: "%.0f", $0 / 1073741824)) } ?? "")
            }
            if let s, !s.throttling.isEmpty { Label(T("Throttling:") + " " + s.throttling.joined(separator: ", "), systemImage: "speedometer").font(.caption).foregroundStyle(.secondary) }
            if let s, !s.ok { Label(T("Clock, voltage and watts: {0}.", T(s.status)), systemImage: "info.circle").font(.caption).foregroundStyle(.orange) }
            Button(charts ? T("Hide historical charts") : T("Show historical charts")) { charts.toggle() }.controlSize(.small)
            if charts {
                Chart {
                    ForEach(PowerPoint.all(m.power)) { p in
                        LineMark(x: .value("Time", p.time), y: .value("Value", p.value), series: .value("Series", p.series))
                            .foregroundStyle(by: .value("Series", p.series))
                    }
                }
                .chartForegroundStyleScale(["Power (W)": Color.orange, "Hot spot (°C)": Color.red, "Core clock (MHz ÷ 10)": Color.blue])
                .frame(height: 180)
                Text(T("The last {0} minutes in which this page was open. Leave it open while you play and look at it afterwards.", m.historySeconds / 60)).font(.caption).foregroundStyle(.secondary)
            }
        }
    }
    /// An app's profile can have its own limit.
    private var powerLimit: Int { m.tune.watts * (p.running?.percent ?? (100 - m.tune.inForce.pptCut)) / 100 }
    private func ghz(_ mhz: Int?) -> String { mhz.map { String(format: "%.2f GHz", Double($0) / 1000) } ?? "–" }
    private func temperatures(_ s: CardStats?) -> String {
        guard let e = s?.edge else { return "" }
        return T("edge {0} °C", e) + (s?.memory.map { ", VRAM \($0) °C" } ?? "")
    }

    // ---- modes ----
    private func fitted(_ p: Tune, _ t: TuneState) -> Tune {
        Tune(uvMv: min(p.uvMv, t.maxUv), pptCut: max(min(p.pptCut, t.maxCut), -t.pptUp), clkCut: max(min(p.clkCut, t.maxClk), -t.clkUp))
    }
    private func isMode(_ p: Tune, _ t: TuneState) -> Bool {
        var now = t.inForce
        if !p.isStock { now.memUp = 0 }
        return fitted(p, t) == now
    }
    private func choose(_ i: Int, _ t: TuneState) {
        guard Tune.presets.indices.contains(i) else { return }
        var next = fitted(Tune.presets[i].tune, t)
        if !next.isStock { next.memUp = m.editTune.memUp }      // a mode does not touch the VRAM clock, Stock does
        m.editTune = next
        m.saveTune(m.editTune)
    }
    private func modeNote(_ t: TuneState) -> String { Tune.presets.first { isMode($0.tune, t) }?.note ?? T("Your own values: {0}.", t.inForce.text) }
    private func powerText(_ t: TuneState, _ cut: Int) -> String { t.watts > 0 ? "\(t.watts * (100 - cut) / 100) W" : "" }
}

// ---------------- a profile ----------------
/// The same cards for a profile, with its apps on top. The voltage stands here too, but it is one setting for all profiles and waits for a restart.
struct ProfileCards: View {
    @EnvironmentObject var m: Model
    @EnvironmentObject var p: ProfileModel
    @ObservedObject private var installed = InstalledApps.shared      // the pictures come with the list
    let profile: AppProfile
    @State private var choosing = false
    init(profile: AppProfile) { self.profile = profile }

    private static var modes: [(name: String, percent: Int?, note: String)] { [      // read again for every use: the language can change
        (T("As Default"), nil, T("The power limit of the Default profile.")),
        (T("Eco"), 70, T("The coolest and quietest: a few FPS less in heavy games.")),
        (T("Medium"), 85, T("Cooler, hardly any FPS less.")),
        (T("Stock"), 100, T("The card's own power limit.")),
        (T("Turbo"), 110, T("The most the card allows: more FPS where the power limit holds it back, hotter and louder.")),
    ] }

    var body: some View {
        VStack(alignment: .leading, spacing: 14) {
            apps
            power
            clocks
        }
    }

    private var apps: some View {
        let front = profile.rules.filter { $0.kind == .front }.count
        return Card(T("Apps"), "square.grid.2x2") {
            if profile.rules.isEmpty { Text(T("No app yet: add the games that start this profile.")).foregroundStyle(.orange) }
            else {
                Text(front == profile.rules.count ? T("The profile is in force while one of these apps is in front.") : front == 0 ? T("The profile is in force while one of these apps runs.")
                     : T("The profile is in force while one of these apps runs; those with a window sign must be in front.")).font(.callout).foregroundStyle(.secondary)
                LazyVGrid(columns: [GridItem(.adaptive(minimum: 150), spacing: 8)], alignment: .leading, spacing: 8) {
                    ForEach(profile.rules) { r in chip(r, mixed: front != 0 && front != profile.rules.count) }
                }
            }
            HStack(spacing: 10) {
                Button { choosing = true } label: { Label(T("Add an app"), systemImage: "plus") }
                    .popover(isPresented: $choosing, arrowEdge: .bottom) { AppPicker { n in choosing = false; p.addApp(profile.id, n) } }
                Button(T("Browse…")) { if let n = AppPicker.choose() { p.addApp(profile.id, n) } }
                Button(T("Edit Rules…")) { p.dialog = .rules(profile.id) }
            }
            if !p.autoSwitch { Text(T("Switch automatically is off (Profile menu): apps do not start profiles.")).font(.caption).foregroundStyle(.orange) }
        }
    }
    private func chip(_ r: ProfileRule, mixed: Bool) -> some View {
        HStack(spacing: 6) {
            Image(nsImage: AppIcon.of(r.name)).resizable().frame(width: 20, height: 20)
            Text(r.name.isEmpty ? T("(no name)") : r.name).lineLimit(1)
            if mixed, r.kind == .front { Image(systemName: "macwindow").font(.caption2).foregroundStyle(.secondary) }
            Spacer(minLength: 0)
            Button { p.removeRule(profile.id, r.id) } label: { Image(systemName: "xmark").font(.caption2).padding(3).contentShape(Rectangle()) }
                .buttonStyle(.plain).foregroundStyle(.secondary).help(T("Remove this app"))
        }
        .padding(.horizontal, 8).padding(.vertical, 5)
        .background(RoundedRectangle(cornerRadius: 8).fill(Color.gray.opacity(0.12)))
        .help(r.kind == .front ? T("while it is in front") : T("while it runs"))
    }

    private var power: some View {
        let watts = m.tune.watts, percent = profile.percent ?? (100 - m.tuneSaved.pptCut)
        let mode = Self.modes.firstIndex { $0.percent == profile.percent } ?? -1
        return Card(T("Power and performance"), "bolt") {
            ChoiceRow(T("Mode:")) {
                Picker(T("Mode"), selection: Binding(get: { mode }, set: { i in if Self.modes.indices.contains(i) { p.change(profile.id) { $0.percent = Self.modes[i].percent } } })) {
                    ForEach(Self.modes.indices, id: \.self) { Text(Self.modes[$0].name).tag($0) }
                }.pickerStyle(.segmented).labelsHidden()
            }
            if mode >= 0 { Text(Self.modes[mode].note).font(.callout).foregroundStyle(.secondary) }
            SliderRow(name: T("Power limit"), detail: watts > 0 ? "\(watts * percent / 100) W" : "", unit: "%", value: Binding(get: { percent }, set: { v in p.change(profile.id) { $0.percent = v } }),
                      range: AppProfile.percents, back: T("As Default"), backOff: profile.percent == nil, goBack: { p.change(profile.id) { $0.percent = nil } })
            Divider()
            ChoiceRow(T("Busy boost:")) {
                Picker(T("Busy boost"), selection: Binding(get: { profile.boost }, set: { v in p.change(profile.id) { $0.boost = v } })) {
                    Text(T("As Default")).tag(Int?.none)
                    ForEach([BoostMode.off, .smart, .always]) { Text($0.name).tag(Int?.some($0.rawValue)) }
                }.pickerStyle(.segmented).labelsHidden().fixedSize()
            }
        }
    }
    private var clocks: some View {
        let t = m.tune
        return Card(T("Clockspeed and Voltage"), "waveform.path.ecg") {
            SliderRow(name: T("GPU clock, highest"), unit: "MHz", value: Binding(get: { profile.maxMHz ?? AppProfile.clocks.upperBound }, set: { v in p.change(profile.id) { $0.maxMHz = v } }),
                      range: AppProfile.clocks, back: T("No limit"), backOff: profile.maxMHz == nil, goBack: { p.change(profile.id) { $0.maxMHz = nil } })
            Text(T("Changes at once with the profile. At a lower clock the card lowers its voltage by itself.")).font(.caption).foregroundStyle(.secondary)
            Divider()
            if t.held { Text(T("The voltage is switched off for safety: see the Default profile.")).foregroundStyle(.orange) }
            else {
                SliderRow(name: T("GPU voltage"), detail: T("(all profiles)"), unit: "mV", value: Binding(get: { -m.editTune.uvMv }, set: { m.editTune.uvMv = -$0 }), range: -t.maxUv...0,
                          back: T("Default"), backOff: m.editTune.uvMv == 0, goBack: { m.editTune.uvMv = 0 })
                Text(T("One voltage for all profiles, in force after a restart: the card takes it only while it starts. Go down in steps of 5 to 10 mV; too low a value freezes a game or the Mac."))
                    .font(.caption).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
            }
        }
    }
}

/// The line under the page while a profile is shown. Save stores the profile and, if it was changed here, the voltage.
struct ProfileButtons: View {
    @EnvironmentObject var m: Model
    @EnvironmentObject var p: ProfileModel
    let profile: AppProfile
    @State private var confirm = false
    init(profile: AppProfile) { self.profile = profile }

    /// The saved settings of Default with the voltage of this page; what else is being changed on Default's page stays there.
    private var voltage: Tune { var t = m.tuneSaved; t.uvMv = m.editTune.uvMv; return t }
    private var voltageChanged: Bool { !m.tune.held && voltage != m.tuneSaved }
    private var above: Bool { (profile.percent ?? 0) > 100 }
    private var bold: Bool { voltageChanged && m.isBold(voltage) }

    var body: some View {
        let old = p.saved.first { $0.id == profile.id }
        HStack(spacing: 10) {
            Button(T("Reset"), role: .destructive) { p.change(profile.id) { $0.percent = nil; $0.maxMHz = nil; $0.boost = nil } }
                .disabled(profile.percent == nil && profile.maxMHz == nil && profile.boost == nil)
            Text(T("{0} · saved: {1}", p.running?.id == profile.id ? T("In force now") : T("Not in force now"), old.map { words($0) } ?? T("not yet"))).font(.caption).foregroundStyle(.secondary).lineLimit(2)
            Spacer()
            Button(T("Revert")) { p.revert(); m.editTune = m.tuneSaved }.disabled(p.edited == p.saved && !voltageChanged)
            Button(T("Save")) { if above || bold { confirm = true } else { save() } }.buttonStyle(.borderedProminent).disabled(m.busy || !(p.dirty || voltageChanged))
        }
        .confirmationDialog(above ? T("Save a power limit above 100 %?") : T("Save {0}?", voltage.text), isPresented: $confirm) {
            Button(T("Save it"), role: .destructive) { save() }
            Button(T("Cancel"), role: .cancel) {}
        } message: {
            Text((above ? T("The card gets hotter and louder in that profile. It stays inside the card's own limits.") : "") + (above && bold ? "\n" : "")
                 + (bold ? T("This is a big step. The picture can break or the Mac can freeze; save your open documents first. After a freeze the next start uses the stock values.") : ""))
        }
    }
    private func save() {
        if voltageChanged {
            m.saveTune(voltage)
            if voltageChanged { return }      // cancelled or refused: nothing else either
        }
        if p.dirty { p.save() }
    }
    private func words(_ x: AppProfile) -> String {
        var out: [String] = []
        if let v = x.percent { out.append(T("power {0} %", v)) }
        if let v = x.maxMHz { out.append(T("GPU clock up to {0} MHz", v)) }
        if let b = x.boost.flatMap({ BoostMode(rawValue: $0) }) { out.append(T("busy boost {0}", b.name.lowercased())) }
        return out.isEmpty ? T("as Default") : out.joined(separator: ", ")
    }
}
