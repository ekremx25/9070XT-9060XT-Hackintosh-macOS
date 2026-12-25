// MenuPanel.swift - the panel under the menu bar item: the card's readings, the profiles and the busy boost to change with one click.
// The idea of a monitor and its modes in a menu bar panel comes from RyzenStatus (https://github.com/DrogaBox/ryzenstatus-utils); no code or design of it is used.
import SwiftUI
import Charts

struct MenuPanel: View {
    @EnvironmentObject var m: Model
    @EnvironmentObject var p: ProfileModel
    @Environment(\.openWindow) private var openWindow
    private let three = [GridItem(.flexible(), spacing: 8), GridItem(.flexible(), spacing: 8), GridItem(.flexible(), spacing: 8)]

    var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            HStack {
                Text("RDNA4 Control").font(.headline)
                Spacer()
                Text(p.running?.name ?? "Default").font(.callout).foregroundStyle(p.running == nil ? Color.secondary : Color.green)
            }
            readings
            history
            if p.supported {
                Divider()
                profiles
                boost
            }
            if !m.pendingChanges.isEmpty { Text("Waiting for a restart: \(m.pendingChanges.joined(separator: ", "))").font(.caption).foregroundStyle(.orange) }
            if let t = p.message { Text(t).font(.caption).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true) }
            Divider()
            Toggle("Open at login", isOn: Binding(get: { p.atLogin }, set: { p.setAtLogin($0) })).toggleStyle(.switch).controlSize(.mini)
            HStack {
                Button { if !AppDelegate.raiseWindow() { openWindow(id: "main") } } label: { Label("Open window", systemImage: "macwindow").frame(maxWidth: .infinity) }
                Button { NSApp.terminate(nil) } label: { Label("Quit", systemImage: "power").frame(maxWidth: .infinity) }
            }
        }
        .padding(14).frame(width: 340)
        .onAppear { m.statsWanted.insert("panel") }
        .onDisappear { m.statsWanted.remove("panel") }
    }

    // ---- readings ----
    private var readings: some View {
        let s = m.stats
        return LazyVGrid(columns: three, spacing: 8) {
            tile("Hot spot", m.hotspot.map { "\($0) °C" }, "thermometer.medium", tempColor(m.hotspot))
            tile("Fan", m.fan.map { "\($0) rpm" }, "fanblades", .blue)
            tile("Power", s?.watts.map { "\($0) W" }, "bolt", .yellow)
            tile("GPU", s?.usage.map { "\($0) %" }, "gauge.with.dots.needle.50percent", .orange)
            tile("Clock", s?.coreMHz.map { "\($0) MHz" }, "waveform.path.ecg", .teal)
            tile("VRAM", s?.vramUsed.map { String(format: "%.1f GB", $0 / 1073741824) }, "memorychip", .purple)
        }
    }
    private func tile(_ name: String, _ value: String?, _ icon: String, _ tint: Color) -> some View {
        VStack(alignment: .leading, spacing: 3) {
            Label(name, systemImage: icon).font(.caption2).foregroundStyle(.secondary).lineLimit(1)
            Text(value ?? "–").font(.system(.callout, design: .rounded).weight(.semibold)).monospacedDigit().foregroundStyle(value == nil ? Color.secondary : tint).lineLimit(1)
        }
        .frame(maxWidth: .infinity, alignment: .leading).padding(8)
        .background(RoundedRectangle(cornerRadius: 8).fill(Color.gray.opacity(0.12)))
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
            Text("Profile").font(.caption).foregroundStyle(.secondary)
            LazyVGrid(columns: three, spacing: 8) {
                mode("Automatic", "by app", "wand.and.stars", on: p.autoSwitch) { p.chooseAutomatic() }
                mode("Default", watts(100 - m.tuneSaved.pptCut), "dial.medium", on: !p.autoSwitch && p.chosen == nil) { p.choose(nil) }
                ForEach(p.saved) { x in
                    mode(x.name, watts(x.percent ?? (100 - m.tuneSaved.pptCut)), icon(x), on: !p.autoSwitch && p.chosen == x.id) { p.choose(x.id) }
                }
            }
            if !p.missingModes.isEmpty {
                Button("Add ready-made modes: " + p.missingModes.map { $0.name }.joined(separator: ", ")) { p.addModes() }.controlSize(.small)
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
    private var boost: some View {
        VStack(alignment: .leading, spacing: 6) {
            HStack {
                Text("Busy boost").font(.caption).foregroundStyle(.secondary)
                Spacer()
                Text("now: \(m.boostInForce.name.lowercased())").font(.caption).foregroundStyle(.secondary)
            }
            Picker("", selection: Binding(get: { p.quickBoost }, set: { p.setQuickBoost($0) })) {
                Text("Auto").tag(Int?.none)
                ForEach([BoostMode.off, .smart, .always]) { Text($0.name).tag(Int?.some($0.rawValue)) }
            }.pickerStyle(.segmented).labelsHidden()
        }
    }
}
