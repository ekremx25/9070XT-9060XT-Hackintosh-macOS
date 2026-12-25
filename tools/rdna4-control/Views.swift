// Views.swift - the window (the profile line, Monitor / Fan / Performance / OC / Video) and the menu bar item.
import SwiftUI
import Charts

@main
struct RDNA4ControlApp: App {
    @NSApplicationDelegateAdaptor(AppDelegate.self) private var delegate
    @StateObject private var model = Model()
    @StateObject private var profiles = ProfileModel()
    var body: some Scene {
        WindowGroup("RDNA4 Control", id: "main") {
            MainView().environmentObject(model).environmentObject(profiles).frame(minWidth: 760, minHeight: 600)
        }
        .windowResizability(.contentMinSize)
        MenuBarExtra {
            MenuPanel().environmentObject(model).environmentObject(profiles)
        } label: {
            Image(nsImage: BarPicture.make(model, profiles))
        }
        .menuBarExtraStyle(.window)
    }
}

struct MainView: View {
    @EnvironmentObject var m: Model
    @EnvironmentObject var p: ProfileModel
    var body: some View {
        VStack(spacing: 0) {
            if p.supported { ProfileBar() }
            TabView(selection: $m.page) {
                MonitorView().tabItem { Label(T("Monitor"), systemImage: "thermometer.medium") }.tag("monitor")
                FanView().tabItem { Label(T("Fan"), systemImage: "fanblades") }.tag("fan")
                PerformanceView().tabItem { Label(T("Performance"), systemImage: "speedometer") }.tag("performance")
                OCView().tabItem { Label(T("OC"), systemImage: "slider.horizontal.3") }.tag("oc")
                VideoView().tabItem { Label(T("Video"), systemImage: "play.rectangle") }.tag("video")
                MenuBarPage().tabItem { Label(T("Menu bar"), systemImage: "menubar.rectangle") }.tag("menubar")
            }
            .padding()
            FooterView()
        }.id(m.language)      // every text again in the new language
    }
}

struct FooterView: View {
    @EnvironmentObject var m: Model
    @State private var confirmRestart = false
    var body: some View {
        HStack(spacing: 12) {
            LanguagePicker()
            if let msg = m.message { Text(msg).foregroundStyle(.secondary).lineLimit(2) }
            Spacer()
            if !m.pendingChanges.isEmpty {
                Label(T("Waiting for a restart: {0}", m.pendingChanges.joined(separator: ", ")), systemImage: "arrow.clockwise.circle").foregroundStyle(.orange)
                Button(T("Restart…")) { confirmRestart = true }
            }
        }
        .padding(.horizontal).padding(.vertical, 10)
        .background(.bar)
        .confirmationDialog(T("Restart the Mac now?"), isPresented: $confirmRestart) {
            Button(T("Restart"), role: .destructive) { Driver.restart() }
            Button(T("Cancel"), role: .cancel) {}
        } message: { Text(T("Save your open documents. Saved settings take effect at startup.")) }
    }
}

// ---------------- Monitor ----------------
struct MonitorView: View {
    @EnvironmentObject var m: Model
    var body: some View {
        VStack(alignment: .leading, spacing: 16) {
            HStack(spacing: 16) {
                Gauge(title: T("Hot spot"), value: m.hotspot.map { "\($0) °C" } ?? "–", tint: tempColor(m.hotspot))
                Gauge(title: T("Fan"), value: m.fan.map { "\($0) rpm" } ?? "–", tint: .blue)
                Gauge(title: T("Busy boost"), value: m.boostInForce.name, tint: m.boostInForce == .off ? .secondary : .green)
            }
            Text(T("Last {0} minutes", m.historySeconds / 60)).font(.headline)
            Chart {
                ForEach(m.samples) { s in
                    LineMark(x: .value("Time", s.time), y: .value("°C", s.hotspotC), series: .value("Series", "Hot spot (°C)"))
                        .foregroundStyle(by: .value("Series", "Hot spot (°C)"))
                    LineMark(x: .value("Time", s.time), y: .value("°C", Double(s.fanRPM) / 40.0), series: .value("Series", "Fan (rpm ÷ 40)"))
                        .foregroundStyle(by: .value("Series", "Fan (rpm ÷ 40)"))
                }
            }
            .chartForegroundStyleScale(["Hot spot (°C)": Color.red, "Fan (rpm ÷ 40)": Color.blue])
            .chartYScale(domain: 20...110)
            .frame(minHeight: 220)
            GroupBox(T("Driver")) {
                Grid(alignment: .leading, horizontalSpacing: 16, verticalSpacing: 6) {
                    GridRow { Text(T("Kernel driver")).foregroundStyle(.secondary); Text(m.kernelVersion) }
                    GridRow { Text(T("Metal driver")).foregroundStyle(.secondary); Text(m.metalVersion) }
                    GridRow { Text(T("Idle fix")).foregroundStyle(.secondary); Text(m.idleFix) }
                    GridRow { Text(T("GPU clock floor")).foregroundStyle(.secondary); Text(m.gfxMinInForce) }
                    GridRow { Text(T("Fan (driver report)")).foregroundStyle(.secondary); Text(m.fanSettings.isEmpty ? "–" : m.fanSettings).lineLimit(2).textSelection(.enabled) }
                }.frame(maxWidth: .infinity, alignment: .leading).padding(4)
            }
            Text(T("Hot spot = the hottest point of the GPU die (not VRAM). Read once a second from the card's own sensor; it puts no load on the GPU."))
                .font(.caption).foregroundStyle(.secondary)
        }
    }
}

func tempColor(_ t: Int?) -> Color {
    guard let t else { return .secondary }
    return t >= 90 ? .red : t >= 80 ? .orange : .green
}

struct Gauge: View {
    let title: String; let value: String; let tint: Color
    var body: some View {
        VStack(alignment: .leading, spacing: 4) {
            Text(title).font(.caption).foregroundStyle(.secondary)
            Text(value).font(.system(size: 30, weight: .semibold, design: .rounded)).foregroundStyle(tint).monospacedDigit()
        }
        .frame(maxWidth: .infinity, alignment: .leading)
        .padding(12)
        .background(RoundedRectangle(cornerRadius: 10).fill(.quaternary.opacity(0.5)))
    }
}

// ---------------- Fan ----------------
struct FanView: View {
    @EnvironmentObject var m: Model
    @EnvironmentObject var p: ProfileModel
    @State private var dragIndex: Int? = nil
    @State private var editing: Bool? = nil      // "Curve" was chosen and nothing is saved yet
    private var inForce: String {
        let curve = m.curveInForce?.nvramValue ?? T("the card's own speed")
        let zero = m.zeroInForce == nil ? "" : m.zeroInForce == true ? T(", Zero RPM on") : T(", Zero RPM off")
        return T("In force now: {0}", curve + zero)
    }
    var body: some View {
        let problem = m.editCurve.problem(m.limits)
        VStack(alignment: .leading, spacing: 12) {
            if p.shownProfile != nil { Label(T("The fan settings are the same in every profile."), systemImage: "info.circle").foregroundStyle(.secondary) }
            HStack {
                Text(T("Fan mode:"))
                Picker(T("Fan mode"), selection: Binding(get: { ownCurve }, set: { choose($0) })) {
                    Text(T("Default (card)")).tag(false)
                    Text(T("Curve")).tag(true)
                }.pickerStyle(.segmented).labelsHidden().fixedSize().disabled(m.busy)
                Toggle(T("Zero RPM"), isOn: Binding(get: { m.zeroSaved ?? m.zeroInForce ?? false }, set: { m.saveZero(fansMayStop: $0) })).disabled(m.busy)
                    .help(T("On: the fans stand still while the card is cool, as the factory setting does. Off: they always turn."))
                Spacer()
                Text(inForce).font(.caption).foregroundStyle(.secondary)
            }
            if ownCurve { editor(problem) } else { card }
        }
    }
    /// Which mode the page shows: the one just chosen, else the one saved for the next start.
    private var ownCurve: Bool { editing ?? (m.curveSaved != nil) }
    private func choose(_ curve: Bool) {
        if curve { editing = true } else { editing = nil; m.saveDefaultFan() }
    }
    private var card: some View {
        VStack(alignment: .leading, spacing: 10) {
            Label(T("The card's own fan profile, as it came from the factory."), systemImage: "fanblades").font(.headline)
            Text(T("The card's firmware sets the fan speed by itself. With Zero RPM on, the fans stand still while the card is cool and start when it gets warm: 0 rpm on the desktop is normal then."))
                .foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
            HStack(spacing: 16) {
                Gauge(title: T("Hot spot"), value: m.hotspot.map { "\($0) °C" } ?? "–", tint: tempColor(m.hotspot))
                Gauge(title: T("Fan"), value: m.fan.map { "\($0) rpm" } ?? "–", tint: .blue)
            }
            Spacer()
        }
    }
    @ViewBuilder private func editor(_ problem: String?) -> some View {
        HStack {
            Text(T("Curves:"))
            ForEach(FanCurve.presets, id: \.name) { p in
                Button(p.name) { m.editCurve = p.curve; m.message = p.note }.help(p.note)
            }
        }
        Chart {
            ForEach(Array(m.editCurve.points.enumerated()), id: \.offset) { i, p in
                LineMark(x: .value("°C", p.temp), y: .value("%", p.pwm), series: .value("E", "yeni"))
                    .foregroundStyle(.blue)
                PointMark(x: .value("°C", p.temp), y: .value("%", p.pwm))
                    .symbolSize(dragIndex == i ? 260 : 160).foregroundStyle(.blue)
                    .annotation(position: .top) { Text("\(p.temp)° · %\(p.pwm)").font(.caption2) }
            }
            if let c = m.curveInForce, c != m.editCurve {
                ForEach(Array(c.points.enumerated()), id: \.offset) { _, p in
                    LineMark(x: .value("°C", p.temp), y: .value("%", p.pwm), series: .value("E", "in force"))
                        .foregroundStyle(.gray.opacity(0.5)).lineStyle(StrokeStyle(lineWidth: 1, dash: [4, 3]))
                }
            }
            if let t = m.hotspot {
                RuleMark(x: .value("°C", t)).foregroundStyle(tempColor(t).opacity(0.6))
                    .annotation(position: .bottom, alignment: .leading) { Text(T("now {0} °C", t)).font(.caption2).foregroundStyle(tempColor(t)) }
            }
        }
        .chartXScale(domain: m.limits.tempMin...m.limits.tempMax)
        .chartYScale(domain: 0...100)
        .chartXAxisLabel(T("Hot spot") + " (°C)")
        .chartYAxisLabel(T("Fan") + " (%)")
        .chartOverlay { proxy in
            GeometryReader { geo in
                Rectangle().fill(.clear).contentShape(Rectangle())
                    .gesture(DragGesture(minimumDistance: 0)
                        .onChanged { v in
                            guard let plot = proxy.plotFrame else { return }
                            let origin = geo[plot].origin
                            let loc = CGPoint(x: v.location.x - origin.x, y: v.location.y - origin.y)
                            if dragIndex == nil {
                                var best: (Int, CGFloat)? = nil
                                for (i, p) in m.editCurve.points.enumerated() {
                                    guard let px = proxy.position(forX: p.temp), let py = proxy.position(forY: p.pwm) else { continue }
                                    let d = hypot(px - loc.x, py - loc.y)
                                    if d < 30 && (best == nil || d < best!.1) { best = (i, d) }
                                }
                                dragIndex = best?.0
                            }
                            guard let i = dragIndex, let t: Double = proxy.value(atX: loc.x), let f: Double = proxy.value(atY: loc.y) else { return }
                            m.editCurve.points[i].temp = min(max(Int(t.rounded()), m.limits.tempMin), m.limits.tempMax)
                            m.editCurve.points[i].pwm = min(max(Int(f.rounded()), m.limits.pwmMin), m.limits.pwmMax)
                        }
                        .onEnded { _ in dragIndex = nil })
            }
        }
        .frame(minHeight: 260)
        Text(T("Drag the points or set them one by one below. Blue = new curve, grey dashed = the one in force now.")).font(.caption).foregroundStyle(.secondary)
        HStack(alignment: .top, spacing: 10) {
            ForEach(0..<FanCurve.pointCount, id: \.self) { i in
                VStack(alignment: .leading, spacing: 4) {
                    Text(T("Point {0}", i + 1)).font(.caption).foregroundStyle(.secondary)
                    Stepper("\(m.editCurve.points[i].temp) °C", value: $m.editCurve.points[i].temp, in: m.limits.tempMin...m.limits.tempMax)
                    Stepper("%\(m.editCurve.points[i].pwm)", value: $m.editCurve.points[i].pwm, in: m.limits.pwmMin...m.limits.pwmMax)
                }
                .padding(8).background(RoundedRectangle(cornerRadius: 8).fill(.quaternary.opacity(0.4)))
            }
        }
        HStack {
            if let problem { Label(problem, systemImage: "exclamationmark.triangle").foregroundStyle(.red) }
            else { Label(T("The curve meets the driver's rules."), systemImage: "checkmark.circle").foregroundStyle(.green) }
            Spacer()
            Button(m.liveTune ? T("Apply") : T("Save curve")) { m.saveCurve(); editing = nil }.keyboardShortcut(.defaultAction).disabled(problem != nil || m.busy)
        }
    }
}

// ---------------- Performance ----------------
struct PerformanceView: View {
    @EnvironmentObject var m: Model
    @State private var gfxMin: Double = 1500
    @State private var gfxMinOn = true
    var body: some View {
        VStack(alignment: .leading, spacing: 16) {
            GroupBox {
                VStack(alignment: .leading, spacing: 8) {
                    Text(T("Busy boost")).font(.headline)
                    Picker(T("Busy boost"), selection: Binding(get: { m.boostSaved }, set: { if $0 != m.boostSaved { m.saveBoost($0) } })) {
                        ForEach([BoostMode.off, .smart, .always]) { Text($0.name).tag($0) }
                    }.pickerStyle(.segmented).labelsHidden().disabled(m.busy)
                    Text(T("While an app keeps the GPU busy the card does not drop into its rest state, so short jobs start at full clock. Smart (needs kernel driver 0.1.195 or newer): games and heavy apps only; browsers, video and windows leave the card to rest. Always: every app, highest clock, but even browser video takes the card to ~120-135 W and 64-68 °C. Off: coolest; scores and FPS are lower."))
                        .font(.callout).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
                    Text(T("Now: {0} · saved: {1}", m.boostInForce.name.lowercased(), m.boostSaved.name.lowercased())).font(.caption)
                }.padding(6)
            }
            GroupBox {
                VStack(alignment: .leading, spacing: 8) {
                    Text(T("GPU clock floor")).font(.headline)
                    Toggle(T("Use a floor"), isOn: $gfxMinOn)
                    HStack {
                        Slider(value: $gfxMin, in: 300...2000, step: 100).disabled(!gfxMinOn)
                        Text(gfxMinOn ? "\(Int(gfxMin)) MHz" : T("off")).monospacedDigit().frame(width: 80, alignment: .trailing)
                    }
                    Text(T("The GPU clock never drops below this value: short jobs such as opening / closing windows start more smoothly; idle power rises a little. The driver allows 300–2000 MHz."))
                        .font(.callout).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
                    HStack {
                        Text(T("Now: {0} · saved: {1}", m.gfxMinInForce, m.gfxMinSaved.map { "\($0) MHz" } ?? T("off"))).font(.caption)
                        Spacer()
                        Button(T("Save")) { m.saveGfxMin(gfxMinOn ? Int(gfxMin) : nil) }.disabled(m.busy)
                    }
                }.padding(6)
            }
            Text(m.live ? T("The busy boost changes at once, the clock floor after a restart.") : T("Both take effect after a restart."))
                .font(.caption).foregroundStyle(.secondary)
            Spacer()
        }
        .onAppear { if let g = m.gfxMinSaved { gfxMin = Double(g); gfxMinOn = true } else { gfxMinOn = false } }
    }
}

// ---------------- OC ----------------
// The layout and the idea of this page are those of LACT's OC page (github.com/ilya-zlobintsev/LACT, the Linux GPU control application, MIT);
// it is written anew for this driver, none of LACT's code is used. The ranges are the card's own limits and the driver's bounds.
struct OCView: View {
    @EnvironmentObject var m: Model
    @EnvironmentObject var p: ProfileModel
    @State private var charts = false
    @State private var confirmBold = false
    var body: some View {
        let t = m.tune
        ScrollView {
            VStack(alignment: .leading, spacing: 14) {
                statistics
                if !t.known {
                    Label(T("The settings need RDNA4 kernel driver 0.1.202 or newer (installed: {0}).", m.kernelVersion), systemImage: "info.circle").foregroundStyle(.secondary)
                } else if let x = p.shownProfile {
                    ProfileSettings(profile: x)
                } else {
                    notices(t)
                    powerSection(t)
                    performanceSection(t)
                    clockSection(t)
                }
            }.padding(.trailing, 10)
        }
        .onAppear { m.statsWanted.insert("page") }
        .onDisappear { m.statsWanted.remove("page") }
    }

    @ViewBuilder private func powerSection(_ t: TuneState) -> some View {
        title(T("Power usage limit"))
        HStack(spacing: 12) {
            Text(powerText(t, m.editTune.pptCut)).monospacedDigit().frame(width: 110, alignment: .leading)
            if t.maxCut > 0 {
                Slider(value: Binding(get: { Double(100 - m.editTune.pptCut) }, set: { m.editTune.pptCut = 100 - Int($0.rounded()) }), in: Double(100 - t.maxCut)...Double(100 + t.pptUp))
                NumberBox(value: Binding(get: { 100 - m.editTune.pptCut }, set: { m.editTune.pptCut = 100 - $0 }), range: (100 - t.maxCut)...(100 + t.pptUp), step: 1)
                Text("%").foregroundStyle(.secondary)
                Button(T("Default")) { m.editTune.pptCut = 0 }.disabled(m.editTune.pptCut == 0)
            } else { Text(T("not supported by this card")).foregroundStyle(.secondary); Spacer() }
        }
    }
    @ViewBuilder private func performanceSection(_ t: TuneState) -> some View {
        title(T("Performance"))
        HStack {
            Text(T("Mode:")).frame(width: 110, alignment: .leading)
            Picker(T("Mode"), selection: Binding(get: { Tune.presets.firstIndex { isMode($0.tune, t) } ?? -1 }, set: { choose($0, t) })) {
                ForEach(Tune.presets.indices, id: \.self) { Text(Tune.presets[$0].name).tag($0) }
            }.pickerStyle(.segmented).labelsHidden().disabled(m.busy)
        }
        Text(modeNote(t)).font(.callout).foregroundStyle(.secondary)
        HStack {
            Text(T("Busy boost:")).frame(width: 110, alignment: .leading)
            Picker(T("Busy boost"), selection: Binding(get: { m.boostSaved }, set: { if $0 != m.boostSaved { m.saveBoost($0) } })) {
                ForEach([BoostMode.off, .smart, .always]) { Text($0.name).tag($0) }
            }.pickerStyle(.segmented).labelsHidden().disabled(m.busy)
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
    @ViewBuilder private func clockSection(_ t: TuneState) -> some View {
        title(T("Clockspeed and Voltage"))
        Text(T("Warning: values above stock make the card hotter, and they, like too low a voltage, can break the picture, close a game or freeze the Mac. Every card is different: small steps."))
            .font(.callout).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
        setting(T("Maximum GPU Clock Offset (MHz)"), value: Binding(get: { -m.editTune.clkCut }, set: { m.editTune.clkCut = -$0 }), range: -t.maxClk...t.clkUp, step: 1)
        setting(T("Maximum VRAM Clock (MHz)"), value: Binding(get: { 2 * (t.memStock + m.editTune.memUp) }, set: { m.editTune.memUp = $0 / 2 - t.memStock }),
                range: 2 * t.memStock...2 * (t.memStock + t.memRoom), step: 2)      // the firmware counts in halves of what is shown
        if t.memRoom > 0 {
            Text(t.memoryMissed ? T("The card did not reach the VRAM clock of this start: this session has no high refresh rate, the next start uses stock values.")
                                : T("The displays hold the VRAM clock while they run; go up in small steps."))
                .font(.callout).foregroundStyle(t.memoryMissed ? Color.orange : Color.secondary)
        }
        setting(T("GPU voltage offset (mV)"), value: Binding(get: { -m.editTune.uvMv }, set: { m.editTune.uvMv = -$0 }), range: -t.maxUv...0, step: 1)
        HStack {
            Button(T("Reset"), role: .destructive) { m.saveTune(Tune()) }.tint(.red).disabled(m.busy || (m.tuneSaved.isStock && t.inForce.isStock))
            Text(T("In force: {0} · saved: {1}", t.inForce.text, m.tuneSaved.text)).font(.caption).foregroundStyle(.secondary)
            Spacer()
            Button(T("Revert")) { m.editTune = t.inForce }.disabled(m.editTune == t.inForce)
            Button(m.liveTune ? T("Apply") : T("Save")) { if isBold(m.editTune, t) { confirmBold = true } else { m.saveTune(m.editTune) } }      // no Return shortcut: Return ends the typing in a number box
                .disabled(m.busy || !t.allows(m.editTune) || (m.editTune == t.inForce && m.editTune == m.tuneSaved && t.status.isEmpty))
        }
        .confirmationDialog(T("Save {0}?", m.editTune.text), isPresented: $confirmBold) {
            Button(T("Save it"), role: .destructive) { m.saveTune(m.editTune) }
            Button(T("Cancel"), role: .cancel) {}
        } message: { Text(T("This is a big step. The picture can break or the Mac can freeze; save your open documents first. After a freeze the next start uses the stock values.")) }
        Text((m.liveTune ? T("Applied at once, without a restart, and again at every start.") : T("Saved now, in force after a restart: the card takes these settings only while it starts, before the displays run at their high rates.")) + T(" The ranges end where the card's own limits end; its voltage cannot be raised. If the Mac freezes, hold the power button: the next start uses the stock values by itself."))
            .font(.caption).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
    }

    // ---- statistics ----
    @ViewBuilder private var statistics: some View {
        let s = m.stats
        title(T("Statistics"))
        HStack {
            Text(T("VRAM Usage:"))
            ProgressView(value: min(s?.vramUsed ?? 0, s?.vramTotal ?? 1), total: s?.vramTotal ?? 1).tint(.green)
            Text(vramText(s)).monospacedDigit()
        }
        Grid(alignment: .leading, horizontalSpacing: 24, verticalSpacing: 6) {
            GridRow { stat(T("GPU Core Clock (Average):"), ghz(s?.coreMHz)); stat(T("GPU Core Clock (Target):"), ghz(s?.targetMHz)) }
            GridRow { stat(T("GPU Voltage:"), s?.millivolts.map { String(format: "%.3f V", Double($0) / 1000) } ?? "–"); stat(T("Temperature:"), temperatures(s)) }
            GridRow { stat(T("GPU Memory Clock:"), ghz(s?.memMHz)); stat(T("GPU Usage:"), s?.usage.map { "\($0) %" } ?? "–") }
            GridRow { stat(T("Power Usage:"), wattsText(s?.watts)); stat(T("Throttling:"), throttling(s)) }
            GridRow { stat(T("Fan:"), m.fan.map { "\($0) rpm" } ?? "–"); stat(T("Settings:"), m.tune.inForce.text) }
        }
        if let s, !s.ok { Text(T("Clock, voltage and watts: {0}.", T(s.status))).font(.caption).foregroundStyle(.secondary) }
        Button { charts.toggle() } label: { Text(charts ? T("Hide historical charts") : T("Show historical charts")).frame(maxWidth: .infinity) }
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
    @ViewBuilder private func notices(_ t: TuneState) -> some View {
        if t.held {
            Label(T("The settings below are switched off for safety: the Mac did not end its last session with them normally (freeze, forced power-off, power cut), or the card did not take them. Choose smaller values and apply them again."), systemImage: "exclamationmark.triangle")
                .foregroundStyle(.orange).fixedSize(horizontal: false, vertical: true)
        } else if !t.status.isEmpty {
            Label(T("The saved setting is not in force: {0}.", t.status), systemImage: "exclamationmark.triangle").foregroundStyle(.orange)
        }
    }

    // ---- small parts ----
    private func title(_ s: String) -> some View { Text(s).font(.title3.bold()).padding(.top, 4) }
    @ViewBuilder private func stat(_ name: String, _ value: String) -> some View {
        HStack { Text(name); Spacer(minLength: 8); Text(value).bold().monospacedDigit().lineLimit(1).truncationMode(.tail) }.frame(maxWidth: .infinity)
    }
    @ViewBuilder private func setting(_ name: String, value: Binding<Int>, range: ClosedRange<Int>, step: Int) -> some View {
        HStack(spacing: 12) {
            Text(name).frame(width: 230, alignment: .leading)
            if range.upperBound - range.lowerBound >= step {
                Slider(value: Binding(get: { Double(value.wrappedValue) }, set: { value.wrappedValue = snapped($0, range, step) }), in: Double(range.lowerBound)...Double(range.upperBound))
                NumberBox(value: value, range: range, step: step)
            } else { Text(T("not supported by this card or driver")).foregroundStyle(.secondary); Spacer() }
        }
    }
    /// To the next step counted from stock: 0, or the lower end of a range that starts at stock (the VRAM clock).
    private func snapped(_ v: Double, _ range: ClosedRange<Int>, _ step: Int) -> Int {
        let from = range.lowerBound > 0 ? range.lowerBound : 0
        let n = from + Int(((v - Double(from)) / Double(step)).rounded()) * step
        return min(max(n, range.lowerBound), range.upperBound)
    }
    private func fitted(_ p: Tune, _ t: TuneState) -> Tune {
        Tune(uvMv: min(p.uvMv, t.maxUv), pptCut: max(min(p.pptCut, t.maxCut), -t.pptUp), clkCut: max(min(p.clkCut, t.maxClk), -t.clkUp))
    }
    /// Worth one more question: a deep undervolt in one step, or anything above stock.
    private func isBold(_ n: Tune, _ t: TuneState) -> Bool {
        (n.uvMv > 50 && n.uvMv > t.inForce.uvMv + 20) || n.pptCut < min(t.inForce.pptCut, 0) || n.clkCut < min(t.inForce.clkCut, 0) || n.memUp > t.inForce.memUp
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
    private func powerText(_ t: TuneState, _ cut: Int) -> String {
        t.watts > 0 ? "\(t.watts * (100 - cut) / 100)/\(t.watts * (100 + t.pptUp) / 100) W" : "\(100 - cut) %"
    }
    private func wattsText(_ w: Int?) -> String {
        guard let w else { return "–" }
        let t = m.tune
        let percent = p.running?.percent ?? (100 - t.inForce.pptCut)      // an app's profile can have its own limit
        return t.watts > 0 ? "\(w)/\(t.watts * percent / 100) W" : "\(w) W"
    }
    private func throttling(_ s: CardStats?) -> String {
        guard let s, s.coreMHz != nil else { return "–" }
        return s.throttling.isEmpty ? T("No") : s.throttling.joined(separator: ", ")
    }
    private func ghz(_ mhz: Int?) -> String { mhz.map { String(format: "%.3f GHz", Double($0) / 1000) } ?? "–" }
    private func vramText(_ s: CardStats?) -> String {
        guard let u = s?.vramUsed, let a = s?.vramTotal else { return "–" }
        return "\(Int(u / 1048576))/\(Int(a / 1048576)) MiB"
    }
    private func temperatures(_ s: CardStats?) -> String {
        guard let e = s?.edge, let h = s?.hotspot else { return m.hotspot.map { T("hot spot: {0} °C", $0) } ?? "–" }
        return T("edge: {0} °C, hot spot: {1} °C", e, h) + (s?.memory.map { T(", memory: {0} °C", $0) } ?? "")
    }
}

/// The number beside a slider: typed or stepped. Where a range ends at stock ("−120 ... 0"), "80" and "-80" mean the same.
struct NumberBox: View {
    @Binding var value: Int
    let range: ClosedRange<Int>, step: Int
    var body: some View {
        HStack(spacing: 4) {
            TextField("", value: Binding(get: { value }, set: { typed($0) }), format: .number.grouping(.never))
                .multilineTextAlignment(.trailing).textFieldStyle(.roundedBorder).frame(width: 60)
            Stepper("", value: Binding(get: { value }, set: { typed($0) }), in: range, step: step).labelsHidden()
        }
    }
    private func typed(_ n: Int) {
        let v = range.upperBound == 0 ? -abs(n) : n
        value = min(max(v, range.lowerBound), range.upperBound)
    }
}

// ---------------- Video (read only) ----------------
/// The Video tab: the Turkish text stands beside the English one, the other languages come from Strings.swift.
func L(_ tr: String, _ en: String) -> String { AppLanguage.now == .tr ? tr : T(en) }
struct VideoView: View {
    @EnvironmentObject var m: Model
    var body: some View {
        let v = m.video
        VStack(alignment: .leading, spacing: 16) {
            GroupBox(L("AV1 / VP9 donanım çözme", "AV1 / VP9 hardware decoding")) {
                Grid(alignment: .leading, horizontalSpacing: 16, verticalSpacing: 6) {
                    GridRow {
                        Text(L("Donanımla AV1 (VideoToolbox)", "Hardware AV1 (VideoToolbox)")).foregroundStyle(.secondary)
                        StatusText(ok: v.hardwareAV1, text: v.hardwareAV1 ? L("var", "yes") : L("yok (AV1 videolar işlemcide çözülür)", "no (AV1 videos are decoded on the CPU)"))
                    }
                    GridRow {
                        Text(L("AV1 eklentisi", "AV1 plug-in")).foregroundStyle(.secondary)
                        StatusText(ok: v.av1Plugin != nil, text: v.av1Plugin.map { L("kurulu, sürüm \($0)", "installed, version \($0)") } ?? L("kurulu değil (\(Driver.av1PluginPath))", "not installed (\(Driver.av1PluginPath))"))
                    }
                    GridRow {
                        Text(T("Metal for Safari")).foregroundStyle(.secondary)
                        StatusText(ok: v.safariMetal, text: (v.safariMetal ? L("açık: ", "on: ") : L("kapalı: ", "off: ")) + v.safariReason)
                    }
                    GridRow {
                        Text(L("Video sürücüsü Safari için", "Video driver for Safari")).foregroundStyle(.secondary)
                        StatusText(ok: v.safariVideo, text: (v.safariVideo ? L("açık: ", "on: ") : L("kapalı: ", "off: ")) + v.safariVideoReason)
                    }
                    GridRow {
                        Text("authenticated-root").foregroundStyle(.secondary)
                        Text(v.authRootDisabled.map { $0 ? L("kapalı (AV1 eklentisi kurulabilir)", "disabled (the AV1 plug-in can be installed)") : L("açık (sistem birimine yazılamaz: AV1 eklentisi kurulamaz; Safari yine kartı kullanır)", "enabled (the system volume cannot be written: no AV1 plug-in; Safari still uses the card)") } ?? "?")
                    }
                }.frame(maxWidth: .infinity, alignment: .leading).padding(4)
            }
            if v.safariHelperThere {
                HStack {
                    if v.safariSwitchedOff || !v.safariMetal {
                        Button(L("Safari'de ekran kartını aç", "Turn Safari's GPU path on")) { m.setSafariGPU(true) }.disabled(m.busy)
                    } else {
                        Button(L("Safari'de ekran kartını kapat", "Turn Safari's GPU path off")) { m.setSafariGPU(false) }.disabled(m.busy)
                    }
                    if v.safariSwitchedOff { Text(L("kapalı (kullanıcı kapattı)", "switched off by you")).font(.caption).foregroundStyle(.secondary) }
                    Spacer()
                }
            }
            Text(L("Safari yolu (rc7l): sürücü, Safari'nin GPU işleminin kod yükleyebildiği bir yerde ikinci bir adla durur (aynı dosyalar, kopya yok, Data biriminde): Safari authenticated-root açıkken de çizer ve H.264 / HEVC'yi kartta çözer. AV1 eklentisi ise sistem biriminde durur; kurulum programı onu yalnızca authenticated-root kapalıyken (isteğe bağlı) kurar. Yoksa AV1 işlemcide çözülür.", "Safari's path (rc7l): the driver also has a second name where Safari's GPU process may load code from (the same files, no copy, on the Data volume): Safari draws and decodes H.264 / HEVC on the card even with authenticated-root enabled. The AV1 plug-in lives on the system volume; the installer adds it (optional) only while authenticated-root is disabled. Otherwise AV1 is decoded on the CPU."))
                .font(.caption).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
            GroupBox {
                VStack(alignment: .leading, spacing: 8) {
                    Text(L("YouTube'da AV1", "AV1 on YouTube")).font(.headline)
                    Text(L("Safari: hiçbir şey gerekmez. YouTube AV1'i (ya da VP9'u) kendisi gönderir; AV1, VP9 ve H.264 / HEVC kartta çözülür.\nEdge / Chrome: eklenti şart değil. Biçimi YouTube seçer (AV1 ya da VP9), kart ikisini de çözer. İsteğe bağlı kullanıcı betiği yalnızca YouTube'un büyük boyutlarda da AV1 göndermesi içindir: Tampermonkey eklentisini kur, eklenti sayfasında (Edge: edge://extensions, Chrome: chrome://extensions) -> Tampermonkey -> Ayrıntılar -> \"Allow user scripts\" (Kullanıcı betiklerine izin ver) aç, sonra aşağıdaki düğmeye bas ve Tampermonkey'nin açtığı sayfada Yükle'ye bas.\nYouTube canlı yayınlarında AV1 yoktur, VP9 kalır (o da kartta).\nKontrol: videoya sağ tık -> Stats for nerds -> Codecs satırında av01 (ya da vp09).", "Safari: nothing to do. YouTube sends AV1 (or VP9) by itself; AV1, VP9 and H.264 / HEVC are decoded on the card.\nEdge / Chrome: no extension is needed. YouTube picks the format (AV1 or VP9) and the card decodes both. The optional user script only makes YouTube send AV1 at the larger sizes too: install the Tampermonkey extension, open the extension page (Edge: edge://extensions, Chrome: chrome://extensions) -> Tampermonkey -> Details -> turn on \"Allow user scripts\", then press the button below and click Install on Tampermonkey's page.\nYouTube live streams have no AV1; they stay VP9 (on the card too).\nCheck: right-click the video -> Stats for nerds -> the Codecs line shows av01 (or vp09)."))
                        .font(.callout).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
                    HStack {
                        Button(L("İsteğe bağlı: Edge/Chrome için YouTube AV1 yardımcısını kur", "Optional: install the YouTube AV1 helper for Edge / Chrome")) { m.openYouTubeAV1Helper() }
                        Spacer()
                    }
                    Text(L("Betiği varsayılan tarayıcıda açar (GitHub, tools/youtube-av1). Betik, AV1 ayrıştırıcısı ve eklenti yapısı github.com/wh0ami7/vcn-video-decoders'tan (MIT, DrogaBox & Izzy).", "Opens the script in the default browser (GitHub, tools/youtube-av1). The script, the AV1 parser and the plug-in structure come from github.com/wh0ami7/vcn-video-decoders (MIT, DrogaBox & Izzy)."))
                        .font(.caption).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
                }.padding(6)
            }
            HStack {
                Text(L("Sınırlar: en fazla 4096x2304; AV1'de 12-bit, 4:4:4 ve superres, VP9'da profil 1 / 3 ve 12-bit işlemcide çözülür.", "Limits: at most 4096x2304; AV1 12-bit, 4:4:4 and superres, VP9 profile 1 / 3 and 12-bit are decoded on the CPU.")).font(.caption).foregroundStyle(.secondary)
                Spacer()
                Button(L("Yenile", "Refresh")) { m.refreshVideo() }
            }
            Spacer()
        }
        .onAppear { m.refreshVideo() }
    }
}

struct StatusText: View {
    let ok: Bool; let text: String
    var body: some View {
        Label(text, systemImage: ok ? "checkmark.circle.fill" : "xmark.circle")
            .foregroundStyle(ok ? Color.green : Color.orange).lineLimit(2).textSelection(.enabled)
    }
}
