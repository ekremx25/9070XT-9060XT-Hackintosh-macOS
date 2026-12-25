// MenuBar.swift - what stands in the menu bar itself: which readings, in which order, each in its own style; and the page where that is chosen.
// A list of readings to switch on, sort and style is an idea of menu bar monitors such as RyzenStatus (https://github.com/DrogaBox/ryzenstatus-utils);
// no code or design of it is used.
import SwiftUI
import AppKit

enum BarStyle: String, CaseIterable, Identifiable {
    case value, name, symbol, graph
    var id: String { rawValue }
    var title: String { self == .value ? T("Value") : self == .name ? T("With name") : self == .symbol ? T("With symbol") : T("Graph") }
}

/// One reading of the menu bar. Kept in the app's settings ("menuBar") as "hotspot:name:1,fan:value:0,...": the order is the order in the menu bar.
struct BarItem: Identifiable, Equatable {
    enum Kind: String, CaseIterable {
        case profile, hotspot, fan, power, usage, clock, vram, heatPower, usageClock
        var title: String {
            switch self {
            case .profile: return T("Profile")
            case .hotspot: return T("Hot spot")
            case .fan: return T("Fan")
            case .power: return T("Power")
            case .usage: return T("GPU usage")
            case .clock: return T("GPU clock")
            case .vram: return T("VRAM in use")
            case .heatPower: return T("Hot spot + power (two lines)")
            case .usageClock: return T("GPU usage + clock (two lines)")
            }
        }
        var symbol: String {
            switch self {
            case .profile: return "slider.horizontal.3"
            case .hotspot, .heatPower: return "thermometer.medium"
            case .fan: return "fanblades"
            case .power: return "bolt"
            case .usage, .usageClock: return "gauge.with.dots.needle.50percent"
            case .clock: return "waveform.path.ecg"
            case .vram: return "memorychip"
            }
        }
        var styles: [BarStyle] { self == .usage ? BarStyle.allCases : [.value, .name, .symbol] }
        /// Read from the card only while somebody shows it; the hot spot and the fan are there anyway.
        var asksCard: Bool { self != .profile && self != .hotspot && self != .fan }
    }
    var kind: Kind
    var style = BarStyle.value
    var shown = false
    var id: String { kind.rawValue }

    /// As the menu bar was before there was a choice: the profile, the hot spot and the fan.
    static var standard: [BarItem] { Kind.allCases.map { BarItem(kind: $0, shown: $0 == .profile || $0 == .hotspot || $0 == .fan) } }
    static func read(_ text: String?) -> [BarItem] {
        var out: [BarItem] = []
        for part in (text ?? "").split(separator: ",") {
            let p = part.split(separator: ":").map { String($0) }
            guard p.count == 3, let k = Kind(rawValue: p[0]), !out.contains(where: { $0.kind == k }) else { continue }
            let s = BarStyle(rawValue: p[1]) ?? .value
            out.append(BarItem(kind: k, style: k.styles.contains(s) ? s : .value, shown: p[2] == "1"))
        }
        if out.isEmpty { return standard }
        for k in Kind.allCases where !out.contains(where: { $0.kind == k }) { out.append(BarItem(kind: k)) }      // a reading a newer version knows
        return out
    }
    static func text(_ list: [BarItem]) -> String { list.map { "\($0.kind.rawValue):\($0.style.rawValue):\($0.shown ? 1 : 0)" }.joined(separator: ",") }
}

/// One reading as it is drawn. `widest` keeps the place of the longest value, so that the menu bar does not move with every digit.
struct BarPart: Identifiable, Equatable {
    struct Line: Equatable { let name: String; let value: String; let widest: String }
    let id: String
    let style: BarStyle
    let symbol: String
    let lines: [Line]
    var graph: [Int] = []
    static let kept = 14      // readings of the graph

    @MainActor static func lines(_ k: BarItem.Kind, _ m: Model, _ p: ProfileModel) -> [Line] {
        let s = m.stats
        switch k {
        case .profile: return p.running.map { [Line(name: "PROFILE", value: String($0.name.prefix(12)), widest: "")] } ?? []
        case .hotspot: return [Line(name: "TEMP", value: m.hotspot.map { "\($0)°" } ?? "–", widest: "88°")]
        case .fan: return [Line(name: "FAN", value: m.fan.map { "\($0) rpm" } ?? "–", widest: "8888 rpm")]
        case .power: return [Line(name: "POWER", value: s?.watts.map { "\($0) W" } ?? "–", widest: "888 W")]
        case .usage: return [Line(name: "GPU", value: s?.usage.map { "\($0) %" } ?? "–", widest: "88 %")]
        case .clock: return [Line(name: "CLOCK", value: s?.coreMHz.map { "\($0) MHz" } ?? "–", widest: "8888 MHz")]
        case .vram: return [Line(name: "VRAM", value: s?.vramUsed.map { String(format: "%.1f GB", $0 / 1073741824) } ?? "–", widest: "88.8 GB")]
        case .heatPower: return lines(.hotspot, m, p) + lines(.power, m, p)
        case .usageClock: return lines(.usage, m, p) + lines(.clock, m, p)
        }
    }
    @MainActor static func all(_ m: Model, _ p: ProfileModel) -> [BarPart] {
        var out: [BarPart] = []
        for i in m.bar where i.shown {
            let l = lines(i.kind, m, p)
            if !l.isEmpty { out.append(BarPart(id: i.id, style: i.style, symbol: i.kind.symbol, lines: l, graph: i.style == .graph ? m.usage : [])) }
        }
        return out
    }
}

private struct BarPartView: View {
    let part: BarPart
    var body: some View {
        HStack(spacing: 3) {
            if part.style == .symbol { Image(systemName: part.symbol).font(.system(size: 12, weight: .medium)) }
            if part.style == .graph { graph }
            if part.lines.count > 1 {
                VStack(alignment: .trailing, spacing: -1) {
                    ForEach(part.lines.indices, id: \.self) { i in
                        HStack(spacing: 3) {
                            if part.style == .name { Text(part.lines[i].name).font(.system(size: 7.5, weight: .semibold)); Spacer(minLength: 0) }
                            value(part.lines[i], 9.5)
                        }
                    }
                }.fixedSize()
            } else if let l = part.lines.first {
                if part.style == .name {
                    VStack(spacing: -1) {
                        Text(l.name).font(.system(size: 7.5, weight: .semibold))
                        value(l, 11)
                    }.fixedSize()
                } else { value(l, 12.5) }
            }
        }
    }
    private func value(_ l: BarPart.Line, _ size: CGFloat) -> some View {
        ZStack(alignment: .trailing) {
            Text(l.widest).hidden()
            Text(l.value)
        }.font(.system(size: size, weight: .medium)).monospacedDigit().lineLimit(1).fixedSize()
    }
    /// The last readings of the GPU usage, the newest on the right.
    private var graph: some View {
        HStack(alignment: .bottom, spacing: 1) {
            ForEach(0..<BarPart.kept, id: \.self) { i in
                let from = BarPart.kept - part.graph.count
                Rectangle().frame(width: 2, height: i < from ? 1 : max(1, 15 * CGFloat(min(part.graph[i - from], 100)) / 100))
            }
        }.frame(height: 15, alignment: .bottom)
    }
}

/// The menu bar takes one text or one picture, not a layout: the readings are drawn into a picture that macOS colours for a light or a dark menu bar.
@MainActor enum BarPicture {
    private static var last: (parts: [BarPart], image: NSImage)?
    static func make(_ m: Model, _ p: ProfileModel) -> NSImage {
        let parts = BarPart.all(m, p)
        if let l = last, l.parts == parts { return l.image }
        var image: NSImage?
        if !parts.isEmpty {
            let r = ImageRenderer(content: HStack(spacing: 9) { ForEach(parts) { BarPartView(part: $0) } }.foregroundStyle(Color.black).frame(height: 22).fixedSize())
            r.scale = 2
            image = r.nsImage
        }
        let out = image ?? NSImage(systemSymbolName: "fanblades", accessibilityDescription: nil) ?? NSImage()      // nothing chosen: the panel must stay in reach
        out.isTemplate = true
        out.accessibilityDescription = "RDNA4 Control " + parts.flatMap { $0.lines }.map { $0.name + " " + $0.value }.joined(separator: ", ")
        last = (parts, out)
        return out
    }
}

struct MenuBarPage: View {
    @EnvironmentObject var m: Model
    @EnvironmentObject var p: ProfileModel
    var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            Text(T("What the menu bar shows")).font(.title3.bold())
            Text(T("Switch on what you want to see, drag the rows into your order and choose how each one looks.")).foregroundStyle(.secondary)
            HStack(spacing: 10) {
                Text(T("Preview:"))
                Image(nsImage: BarPicture.make(m, p)).renderingMode(.template)
                    .padding(.horizontal, 10).padding(.vertical, 3)
                    .background(RoundedRectangle(cornerRadius: 6).fill(Color.gray.opacity(0.18)))
                Spacer()
                Button(T("Reset")) { m.bar = BarItem.standard }.disabled(m.bar == BarItem.standard)
            }
            List {
                ForEach($m.bar) { $item in row($item) }
                    .onMove { from, to in m.bar.move(fromOffsets: from, toOffset: to) }
            }
            Text(T("Power, clock, usage and VRAM are read from the card every 4 seconds while they stand in the menu bar. While a video plays the card may give no reading: a dash stands there then. The profile shows only while one is in force."))
                .font(.caption).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
        }
        .onAppear { m.statsWanted.insert("menubar") }      // the rows show their values, chosen or not
        .onDisappear { m.statsWanted.remove("menubar") }
    }
    private func row(_ item: Binding<BarItem>) -> some View {
        let i = item.wrappedValue
        return HStack(spacing: 10) {
            Image(systemName: "line.3.horizontal").foregroundStyle(.tertiary)
            Toggle("", isOn: item.shown).labelsHidden().toggleStyle(.switch).controlSize(.small)
            Label(i.kind.title, systemImage: i.kind.symbol).foregroundStyle(i.shown ? Color.primary : Color.secondary)
            Spacer()
            Text(BarPart.lines(i.kind, m, p).map { $0.value }.joined(separator: " · ")).font(.callout).monospacedDigit().foregroundStyle(.secondary)
            Picker("", selection: item.style) { ForEach(i.kind.styles) { s in Text(s.title).tag(s) } }.labelsHidden().frame(width: 140).disabled(!i.shown)
        }.padding(.vertical, 3)
    }
}
