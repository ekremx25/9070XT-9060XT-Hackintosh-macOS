// MenuPanel.swift - the panel under the menu bar item: the card's readings, the profiles and the busy boost to change with one click.
// The idea of a monitor and its modes in a menu bar panel comes from RyzenStatus (https://github.com/DrogaBox/ryzenstatus-utils); no code or design of it is used.
import SwiftUI
import Charts

struct MenuPanel: View {
    @EnvironmentObject var m: Model
    @EnvironmentObject var p: ProfileModel
    @Environment(\.openWindow) private var openWindow
    @State private var askRestart = false
    private let three = [GridItem(.flexible(), spacing: 8), GridItem(.flexible(), spacing: 8), GridItem(.flexible(), spacing: 8)]

    var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            HStack {
                Text("RDNA4 Control").font(.headline)
                Spacer()
                Text(p.staying ?? p.running?.name ?? T("Default")).font(.callout).foregroundStyle(p.running == nil && p.staying == nil ? Color.secondary : Color.green)
            }
            readings
            history
            if p.supported {
                Divider()
                profiles
                boost
            }
            Divider()
            fan
            if !m.pendingChanges.isEmpty { restart }
            if let t = m.message { Text(t).font(.caption).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true) }
            if let t = p.message { Text(t).font(.caption).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true) }
            Divider()
            HStack {
                Toggle(T("Open at login"), isOn: Binding(get: { p.atLogin }, set: { p.setAtLogin($0) })).toggleStyle(.switch).controlSize(.mini)
                Spacer()
                LanguagePicker()
            }
            HStack {
                Button { openMain() } label: { Label(T("Open window"), systemImage: "macwindow").frame(maxWidth: .infinity) }
                Button { NSApp.terminate(nil) } label: { Label(T("Quit"), systemImage: "power").frame(maxWidth: .infinity) }
            }
        }
        .padding(14).frame(width: 340).id(m.language)
        .onAppear { m.statsWanted.insert("panel") }
        .onDisappear { m.statsWanted.remove("panel"); askRestart = false }
    }

    // ---- readings ----
    private var readings: some View {
        let s = m.stats
        return VStack(alignment: .leading, spacing: 6) {
            LazyVGrid(columns: three, spacing: 8) {
                tile(.hotspot, T("Hot spot"), m.hotspot.map { "\($0) °C" }, "thermometer.medium", tempColor(m.hotspot))
                tile(.fan, T("Fan"), m.fan.map { "\($0) rpm" }, "fanblades", .blue)
                tile(.power, T("Power"), s?.watts.map { "\($0) W" }, "bolt", .yellow)
                tile(.usage, T("GPU"), s?.usage.map { "\($0) %" }, "gauge.with.dots.needle.50percent", .orange)
                tile(.clock, T("Clock"), s?.coreMHz.map { "\($0) MHz" }, "waveform.path.ecg", .teal)
                tile(.vram, T("VRAM"), s?.vramUsed.map { String(format: "%.1f GB", $0 / 1073741824) }, "memorychip", .purple)
            }
            if let s, !s.ok { Text(T(s.status)).font(.caption2).foregroundStyle(.orange).fixedSize(horizontal: false, vertical: true) }
            HStack {
                Text(T("Click a reading: it shows in the menu bar.")).font(.caption2).foregroundStyle(.secondary)
                Spacer()
                Button(T("Order and look…")) { m.page = "menubar"; openMain() }.controlSize(.mini)
            }
        }
    }
    private func openMain() { if !AppDelegate.raiseWindow() { openWindow(id: "control") } }
    private func tile(_ kind: BarItem.Kind, _ name: String, _ value: String?, _ icon: String, _ tint: Color) -> some View {
        Button { m.toggleBar(kind) } label: {
            VStack(alignment: .leading, spacing: 3) {
                HStack(spacing: 2) {
                    Label(name, systemImage: icon).font(.caption2).foregroundStyle(.secondary).lineLimit(1)
                    Spacer(minLength: 0)
                    if m.inBar(kind) { Image(systemName: "menubar.arrow.up.rectangle").font(.caption2).foregroundStyle(Color.accentColor) }
                }
                Text(value ?? "–").font(.system(.callout, design: .rounded).weight(.semibold)).monospacedDigit().foregroundStyle(value == nil ? Color.secondary : tint).lineLimit(1)
            }
            .frame(maxWidth: .infinity, alignment: .leading).padding(8)
            .background(RoundedRectangle(cornerRadius: 8).fill(Color.gray.opacity(0.12)))
            .overlay(RoundedRectangle(cornerRadius: 8).strokeBorder(m.inBar(kind) ? Color.accentColor.opacity(0.6) : Color.clear))
            .contentShape(Rectangle())
        }.buttonStyle(.plain).help(m.inBar(kind) ? T("Click: take it out of the menu bar") : T("Click: show it in the menu bar"))
    }
    private var history: some View {
        let last = Array(m.samples.suffix(90))
        return Chart(last) { s in
            LineMark(x: .value("t", s.time), y: .value("°C", s.hotspotC)).foregroundStyle(tempColor(m.hotspot)).interpolationMethod(.monotone)
        }
        .chartXAxis(.hidden).chartYScale(domain: 20...110)
        .chartYAxis { AxisMarks(values: [30, 60, 90]) { _ in AxisGridLine(); AxisValueLabel() } }
        .frame(height: 56)
    }

    // ---- modes ----
    private var profiles: some View {
        VStack(alignment: .leading, spacing: 8) {
            Text(T("Profile")).font(.caption).foregroundStyle(.secondary)
            LazyVGrid(columns: three, spacing: 8) {
                mode(T("Automatic"), T("by app"), "wand.and.stars", on: p.autoSwitch) { p.chooseAutomatic() }
                mode(T("Default"), watts(100 - m.tuneSaved.pptCut), "dial.medium", on: !p.autoSwitch && p.chosen == nil) { p.choose(nil) }
                ForEach(p.saved) { x in
                    mode(x.name, watts(x.percent ?? (100 - m.tuneSaved.pptCut)), icon(x), on: !p.autoSwitch && p.chosen == x.id) { p.choose(x.id) }
                }
            }
            if !p.missingModes.isEmpty {
                Button(T("Add ready-made modes: {0}", p.missingModes.map { $0.name }.joined(separator: ", "))) { p.addModes() }.controlSize(.small)
            }
            if p.canAddDaily {
                Button(T("Add a profile for daily use")) { p.addDaily() }.controlSize(.small)
                    .help(T("While a browser or another everyday app is in front, the GPU stays at or below {0} MHz. Every other app gets your own settings.", ProfileModel.dailyMHz))
            }
            if p.waitsForCard {
                Text(T("The profile changes as soon as the card is free. While a video plays it cannot change.")).font(.caption2).foregroundStyle(.orange).fixedSize(horizontal: false, vertical: true)
            }
        }
    }
    private func mode(_ name: String, _ note: String, _ icon: String, on: Bool, _ act: @escaping () -> Void) -> some View {
        Button(action: act) {
            VStack(spacing: 3) {
                Image(systemName: icon).font(.title3)
                Text(name).font(.caption).fontWeight(on ? .bold : .regular).lineLimit(1)
                Text(note).font(.caption2).foregroundStyle(.secondary).lineLimit(1)
            }
            .frame(maxWidth: .infinity).padding(.vertical, 8).contentShape(Rectangle())
        }
        .buttonStyle(.plain)
        .background(RoundedRectangle(cornerRadius: 8).fill(on ? Color.accentColor.opacity(0.30) : Color.gray.opacity(0.12)))
        .overlay(RoundedRectangle(cornerRadius: 8).strokeBorder(on ? Color.accentColor : Color.clear))
    }
    private func watts(_ percent: Int) -> String { m.tune.watts > 0 ? "\(m.tune.watts * percent / 100) W" : "\(percent) %" }
    private func icon(_ x: AppProfile) -> String {
        let v = x.percent ?? (100 - m.tuneSaved.pptCut)
        return v <= 75 ? "leaf" : v < 100 ? "scalemass" : v == 100 ? "bolt" : "flame"
    }
    // ---- the fan: saved here, taken by the card at its next start ----
    private var fan: some View {
        VStack(alignment: .leading, spacing: 6) {
            HStack {
                Text(T("Fan")).font(.caption).foregroundStyle(.secondary)
                Spacer()
                Text(T("changes after a restart")).font(.caption2).foregroundStyle(.secondary)
            }
            Picker("", selection: Binding(get: { fanMode }, set: { i in chooseFan(i) })) {
                Text(T("Default")).tag(0)
                ForEach(FanCurve.presets.indices, id: \.self) { i in Text(FanCurve.presets[i].name).tag(i + 1) }
                if fanMode < 0 { Text(T("Own")).tag(-1) }
            }.pickerStyle(.segmented).labelsHidden().disabled(m.busy)
            Toggle(T("Zero RPM (the fans stop while the card is cool)"), isOn: Binding(get: { m.zeroSaved ?? m.zeroInForce ?? false }, set: { m.saveZero(fansMayStop: $0) }))
                .toggleStyle(.switch).controlSize(.mini).disabled(m.busy)
        }
    }
    /// 0 = the card's own speed, 1... = a ready-made curve, -1 = a curve drawn on the Fan page.
    private var fanMode: Int {
        guard let c = m.curveSaved else { return 0 }
        return FanCurve.presets.firstIndex { $0.curve == c }.map { $0 + 1 } ?? -1
    }
    private func chooseFan(_ i: Int) {
        guard i != fanMode, i >= 0 else { return }
        m.saveFan(i == 0 ? nil : FanCurve.presets[i - 1].curve)
    }
    private var restart: some View {
        VStack(alignment: .leading, spacing: 6) {
            Text(T("Waiting for a restart: {0}", m.pendingChanges.joined(separator: ", "))).font(.caption).foregroundStyle(.orange).fixedSize(horizontal: false, vertical: true)
            if askRestart {
                HStack {
                    Text(T("Save your open documents first.")).font(.caption)
                    Spacer()
                    Button(T("Cancel")) { askRestart = false }.controlSize(.small)
                    Button(T("Restart now")) { askRestart = false; Driver.restart() }.controlSize(.small).tint(.red)
                }
            } else { Button(T("Restart…")) { askRestart = true }.controlSize(.small) }
        }
    }
    private var boost: some View {
        VStack(alignment: .leading, spacing: 6) {
            HStack {
                Text(T("Busy boost")).font(.caption).foregroundStyle(.secondary)
                Spacer()
                Text(T("now: {0}", m.boostInForce.name.lowercased())).font(.caption).foregroundStyle(.secondary)
            }
            Picker("", selection: Binding(get: { p.quickBoost }, set: { p.setQuickBoost($0) })) {
                Text(T("Auto")).tag(Int?.none)
                ForEach([BoostMode.off, .smart, .always]) { Text($0.name).tag(Int?.some($0.rawValue)) }
            }.pickerStyle(.segmented).labelsHidden()
        }
    }
}
