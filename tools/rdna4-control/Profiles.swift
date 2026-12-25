// Profiles.swift - settings for one application (kernel driver 0.1.203): a power limit, a highest GPU clock and the busy boost that switch by themselves
// when a game starts or comes to the front, and back when it ends. The idea and the rules (the first profile in the list that fits wins) are LACT's
// settings profiles (https://github.com/ilya-zlobintsev/LACT, MIT); the code is this project's.
//
// The values are saved in NVRAM (navi48-profiles, macOS asks for the administrator's password); the driver is only told the number of a saved profile
// ("Navi48,Apply" = "profile:N") and goes back to the OC page's settings when nobody asks for 100 s. Which application belongs to which profile stays
// in ~/Library/Application Support/RDNA4 Control/profiles.json. Voltage and fan are the same for every application: the card takes them at a start only.
import SwiftUI
import AppKit
import ServiceManagement
import UniformTypeIdentifiers

struct AppRule: Codable, Hashable {
    var bundleID: String?
    var name: String
    var path: String?
    init(bundleID: String?, name: String, path: String?) { self.bundleID = bundleID; self.name = name; self.path = path }
    init(_ a: NSRunningApplication) {
        self.init(bundleID: a.bundleIdentifier, name: a.localizedName ?? a.executableURL?.lastPathComponent ?? "?", path: (a.bundleURL ?? a.executableURL)?.path)
    }
    /// Windows games (CrossOver, Wine) and Java games can share one program or have no identifier: there the name decides as well.
    func fits(_ a: NSRunningApplication) -> Bool {
        if let b = bundleID, !b.isEmpty { return a.bundleIdentifier == b && (!shared || a.localizedName == name) }
        return a.localizedName == name && (a.bundleIdentifier ?? "").isEmpty
    }
    private var shared: Bool { let b = (bundleID ?? "").lowercased(); return b.contains("wine") || b.contains("crossover") || b.contains("java") || b.contains("whisky") }
}

struct AppProfile: Codable, Identifiable, Equatable {
    static let most = 8, percents = 70...110, clocks = 1000...3500
    var id = UUID()
    var name = "New profile"
    var percent: Int? = nil      // of the card's own power limit; nil = as on the OC page
    var maxMHz: Int? = nil       // nil = no limit
    var boost: Int? = nil        // BoostMode; nil = as saved
    var inFront = false          // only while the application is in front; else as long as it runs
    var apps: [AppRule] = []
    var nvramValue: String { "\(percent ?? 0):\(maxMHz ?? 0):\(boost.map { String($0) } ?? "-")" }
    static func nvramText(_ all: [AppProfile]) -> String { all.map { $0.nvramValue }.joined(separator: ",") }
    /// What a file from elsewhere may hold is brought into the range the driver takes.
    var checked: AppProfile {
        var p = self
        if let v = p.percent { p.percent = min(max(v, Self.percents.lowerBound), Self.percents.upperBound) }
        if let v = p.maxMHz { p.maxMHz = min(max(v, Self.clocks.lowerBound), Self.clocks.upperBound) }
        if let b = p.boost, BoostMode(rawValue: b) == nil { p.boost = nil }
        return p
    }
}

/// "12 2 in force: power limit 243 W (80 %), highest clock 2600 MHz"
struct ProfileAnswer: Equatable {
    let number: Int, slot: Int, text: String
    init?(_ s: String) {
        let p = s.split(separator: " ", maxSplits: 2).map { String($0) }
        guard p.count == 3, let n = Int(p[0]), let k = Int(p[1]) else { return nil }
        number = n; slot = k; text = p[2]
    }
    var inForce: Bool { text.hasPrefix("in force") }
    var starting: Bool { slot == 0 && (text.hasPrefix("ready") || text.hasPrefix("waiting")) }
}

@MainActor
final class ProfileModel: ObservableObject {
    struct File: Codable { var mode: String = "auto"; var profiles: [AppProfile] = [] }
    static let automatic = "auto", off = "off"      // else the id of the profile chosen by hand

    @Published var saved: [AppProfile] = []
    @Published var edited: [AppProfile] = []
    @Published var selected: UUID? = nil
    @Published var mode = ProfileModel.automatic
    @Published var answer: ProfileAnswer? = nil
    @Published var inNVRAM = ""
    @Published var message: String? = nil
    @Published var atLogin = false
    @Published var askedSlot = 0
    private var askedAt = Date.distantPast
    private var observers: [NSObjectProtocol] = []
    private var timer: Timer?
    private var activity: NSObjectProtocol?

    private static let url: URL = FileManager.default.homeDirectoryForCurrentUser.appendingPathComponent("Library/Application Support/RDNA4 Control/profiles.json")

    init() {
        if let d = try? Data(contentsOf: Self.url), let f = try? JSONDecoder().decode(File.self, from: d) {
            saved = Array(f.profiles.prefix(AppProfile.most)).map { $0.checked }; mode = f.mode
        }
        edited = saved; selected = saved.first?.id
        atLogin = SMAppService.mainApp.status == .enabled
        refresh()
        for n in [NSWorkspace.didLaunchApplicationNotification, NSWorkspace.didTerminateApplicationNotification, NSWorkspace.didActivateApplicationNotification] {
            observers.append(NSWorkspace.shared.notificationCenter.addObserver(forName: n, object: nil, queue: .main) { [weak self] _ in
                Task { @MainActor in self?.look() }
            })
        }
        timer = Timer.scheduledTimer(withTimeInterval: 3, repeats: true) { [weak self] _ in Task { @MainActor in self?.refresh(); self?.look() } }
        look()
    }

    var supported: Bool { answer != nil }
    var dirty: Bool { edited != saved || AppProfile.nvramText(edited) != inNVRAM }
    /// The driver's slots are the saved list in its order; as long as the two differ no number means anything.
    private var usable: Bool { supported && !saved.isEmpty && AppProfile.nvramText(saved) == inNVRAM }
    var running: AppProfile? { answer.flatMap { $0.inForce && saved.indices.contains($0.slot - 1) && usable ? saved[$0.slot - 1] : nil } }

    func refresh() {
        answer = Driver.bringupProperty("Navi48,Profile").flatMap { ProfileAnswer($0) }
        inNVRAM = Driver.nvram("navi48-profiles") ?? ""
    }

    /// Which profile the applications ask for now; 0 = the settings of the OC page.
    private func wanted() -> Int {
        if mode == Self.off { return 0 }
        if mode != Self.automatic { return (saved.firstIndex { $0.id.uuidString == mode } ?? -1) + 1 }
        let all: [NSRunningApplication] = NSWorkspace.shared.runningApplications.filter { !$0.isTerminated }
        let front: [NSRunningApplication] = NSWorkspace.shared.frontmostApplication.map { [$0] } ?? []
        for (i, p) in saved.enumerated() {
            let looked = p.inFront ? front : all
            for rule in p.apps where looked.contains(where: { rule.fits($0) }) { return i + 1 }
        }
        return 0
    }
    /// The driver takes a profile back when nobody asks for it for 100 s: macOS must not slow this app's timer down while one is in force.
    private func stayAwake(_ on: Bool) {
        if on, activity == nil { activity = ProcessInfo.processInfo.beginActivity(options: .userInitiatedAllowingIdleSystemSleep, reason: "an app's profile is in force") }
        else if !on, let a = activity { ProcessInfo.processInfo.endActivity(a); activity = nil }
    }
    func look() {
        guard usable else {
            if askedSlot != 0, Driver.applyLive("profile:0") { askedSlot = 0; stayAwake(false) }
            return
        }
        let slot = wanted()
        guard slot != askedSlot || (slot != 0 && Date().timeIntervalSince(askedAt) >= 30) else { return }
        if Driver.applyLive("profile:\(slot)") { askedSlot = slot; askedAt = Date(); stayAwake(slot != 0) }
    }
    func setMode(_ m: String) { mode = m; write(); look() }

    func add() {
        guard edited.count < AppProfile.most else { return }
        let p = AppProfile(name: "Profile \(edited.count + 1)"); edited.append(p); selected = p.id
    }
    func remove(_ id: UUID) {
        edited.removeAll { $0.id == id }
        if selected == id { selected = edited.first?.id }
    }
    func move(_ id: UUID, by d: Int) {
        guard let i = edited.firstIndex(where: { $0.id == id }), edited.indices.contains(i + d) else { return }
        edited.swapAt(i, i + d)
    }
    func revert() { edited = saved; if !edited.contains(where: { $0.id == selected }) { selected = edited.first?.id } }

    func save() {
        let list = edited.map { $0.checked }, text = AppProfile.nvramText(list)
        message = nil
        if text != inNVRAM {
            let set = text.isEmpty ? "( /usr/sbin/nvram -d navi48-profiles 2>/dev/null || /usr/bin/true )" : "/usr/sbin/nvram navi48-profiles=\(text)"
            if let err = Driver.runAsAdmin([set, "/usr/sbin/nvram navi48-profiles-run=0"], prompt: "RDNA4 Control will save the settings of your apps.") {
                message = err.contains("-128") || err.lowercased().contains("cancel") ? "Cancelled, nothing changed." : "Could not save: \(err)"
                return
            }
            _ = Driver.applyLive("profile:0"); askedSlot = 0
            _ = Driver.applyLive("profiles")
        }
        saved = list; edited = list
        if mode != Self.automatic, mode != Self.off, !saved.contains(where: { $0.id.uuidString == mode }) { mode = Self.automatic }
        refresh()
        message = write() ? "Saved. It works at once, without a restart." : "The values are saved, but the list of apps could not be written."
        look()
    }
    @discardableResult private func write() -> Bool {
        do {
            try FileManager.default.createDirectory(at: Self.url.deletingLastPathComponent(), withIntermediateDirectories: true)
            try JSONEncoder().encode(File(mode: mode, profiles: saved)).write(to: Self.url, options: .atomic)
            return true
        } catch { return false }
    }
    func setAtLogin(_ on: Bool) {
        do { if on { try SMAppService.mainApp.register() } else { try SMAppService.mainApp.unregister() }; message = nil }
        catch { message = "macOS did not change the login item: \(error.localizedDescription)" }
        atLogin = SMAppService.mainApp.status == .enabled
    }
}

/// Started as a login item only the menu bar item shows; when the app ends, the card goes back to the OC page's settings.
final class AppDelegate: NSObject, NSApplicationDelegate {
    func applicationDidFinishLaunching(_ notification: Notification) {
        let e = NSAppleEventManager.shared().currentAppleEvent
        // 'oapp' with 'prdt' = 'lgit': launched as a login item (AERegistry.h)
        guard e?.eventID == 0x6f617070, e?.paramDescriptor(forKeyword: 0x70726474)?.enumCodeValue == 0x6c676974 else { return }
        Task { @MainActor in for w in NSApp.windows where w.canBecomeMain { w.close() } }
    }
    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool { false }
    func applicationWillTerminate(_ notification: Notification) { _ = Driver.applyLive("profile:0") }
}

struct ProfilesView: View {
    @EnvironmentObject var m: Model
    @EnvironmentObject var p: ProfileModel
    @State private var confirmAbove = false

    var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            if !p.supported {
                Label("This needs the kernel driver 0.1.203 or newer.", systemImage: "exclamationmark.triangle").foregroundStyle(.orange)
                Spacer()
            } else {
                HStack {
                    Text("Active:")
                    Picker("Active", selection: Binding(get: { p.mode }, set: { p.setMode($0) })) {
                        Text("Automatic, by app").tag(ProfileModel.automatic)
                        Text("Off (OC page only)").tag(ProfileModel.off)
                        ForEach(p.saved) { Text("Always: \($0.name)").tag($0.id.uuidString) }
                    }.labelsHidden().fixedSize()
                    Spacer()
                    Toggle("Open at login", isOn: Binding(get: { p.atLogin }, set: { p.setAtLogin($0) }))
                        .help("The profiles switch only while RDNA4 Control runs. Opened at login it shows in the menu bar only.")
                }
                Label(status, systemImage: p.running == nil ? "circle" : "checkmark.circle.fill").foregroundStyle(p.running == nil ? Color.secondary : Color.green)
                HStack(alignment: .top, spacing: 14) {
                    list.frame(width: 210)
                    Divider()
                    if let x = p.edited.first(where: { $0.id == p.selected }) { ScrollView { editor(binding(x)).padding(.trailing, 6) } }
                    else {
                        VStack(alignment: .leading, spacing: 8) {
                            Text("Settings that switch with the app").font(.headline)
                            Text("Add a profile, choose a game and give it its own power limit, highest GPU clock and busy boost. When the game starts they are in force at once; when it ends, the settings of the OC page come back.")
                                .foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
                        }
                        Spacer()
                    }
                }
                HStack {
                    Text(p.message ?? "Voltage, VRAM clock and fan are the same for every app: the card takes them only while it starts.").font(.caption).foregroundStyle(.secondary)
                    Spacer()
                    Button("Revert") { p.revert() }.disabled(p.edited == p.saved)
                    Button("Save") { if p.edited.contains(where: { ($0.percent ?? 0) > 100 }) && p.edited != p.saved { confirmAbove = true } else { p.save() } }.disabled(!p.dirty)
                }
            }
        }
        .confirmationDialog("Save a power limit above 100 %?", isPresented: $confirmAbove) {
            Button("Save it", role: .destructive) { p.save() }
            Button("Cancel", role: .cancel) {}
        } message: { Text("The card gets hotter and louder in that app. It stays inside the card's own limits.") }
    }

    /// By identity, not by position: a deleted profile must not leave a binding to an index that is gone.
    private func binding(_ x: AppProfile) -> Binding<AppProfile> {
        Binding(get: { p.edited.first { $0.id == x.id } ?? x }, set: { v in if let i = p.edited.firstIndex(where: { $0.id == x.id }) { p.edited[i] = v } })
    }
    private var status: String {
        guard let a = p.answer else { return "" }
        if p.edited.isEmpty && p.saved.isEmpty { return "No profiles yet: the settings of the OC page are in force." }
        if let r = p.running { return "\(r.name): \(a.text.replacingOccurrences(of: "in force: ", with: ""))" }
        if a.slot == 0 { return a.inForce || a.text.hasPrefix("ready") ? "The settings of the OC page are in force." : a.text }
        return "\(p.saved.indices.contains(a.slot - 1) ? p.saved[a.slot - 1].name : "Profile \(a.slot)"): \(a.text)"
    }

    private var list: some View {
        VStack(alignment: .leading, spacing: 6) {
            ForEach(p.edited) { x in
                Button { p.selected = x.id } label: {
                    VStack(alignment: .leading, spacing: 2) {
                        Text(x.name.isEmpty ? "Unnamed" : x.name).fontWeight(p.running?.id == x.id ? .bold : .regular).lineLimit(1)
                        Text(x.apps.isEmpty ? "no app yet" : x.apps.map { $0.name }.joined(separator: ", ")).font(.caption).foregroundStyle(.secondary).lineLimit(1)
                    }.frame(maxWidth: .infinity, alignment: .leading).padding(8).contentShape(Rectangle())
                }
                .buttonStyle(.plain)
                .background(RoundedRectangle(cornerRadius: 8).fill(p.selected == x.id ? Color.accentColor.opacity(0.18) : Color.gray.opacity(0.08)))
            }
            HStack {
                Button { p.add() } label: { Label("Add profile", systemImage: "plus") }.disabled(p.edited.count >= AppProfile.most)
                Spacer()
                if let id = p.selected, p.edited.count > 1 {
                    Button { p.move(id, by: -1) } label: { Image(systemName: "arrow.up") }.help("The first profile in the list that fits wins.")
                    Button { p.move(id, by: 1) } label: { Image(systemName: "arrow.down") }
                }
            }
        }
    }

    private func editor(_ x: Binding<AppProfile>) -> some View {
        let v = x.wrappedValue, watts = m.tune.watts
        return VStack(alignment: .leading, spacing: 12) {
            HStack {
                TextField("Name", text: x.name).textFieldStyle(.roundedBorder)
                Button("Delete", role: .destructive) { p.remove(v.id) }
            }
            Text("Apps").font(.headline)
            ForEach(v.apps, id: \.self) { a in
                HStack {
                    if let path = a.path { Image(nsImage: NSWorkspace.shared.icon(forFile: path)).resizable().frame(width: 20, height: 20) }
                    Text(a.name)
                    Spacer()
                    Button { x.wrappedValue.apps.removeAll { $0 == a } } label: { Image(systemName: "minus.circle") }.buttonStyle(.plain)
                }
            }
            HStack {
                Menu("Add a running app") {
                    ForEach(candidates(v), id: \.self) { a in Button(a.name) { x.wrappedValue.apps.append(a) } }
                }.fixedSize()
                Button("Choose…") { choose(x) }
                Spacer()
                Toggle("Only while it is in front", isOn: x.inFront)
            }
            Divider()
            row("Power limit", on: Binding(get: { v.percent != nil }, set: { x.wrappedValue.percent = $0 ? 80 : nil }), off: "as on the OC page") {
                Slider(value: Binding(get: { Double(x.wrappedValue.percent ?? 100) }, set: { x.wrappedValue.percent = Int($0.rounded()) }), in: 70...110)
                NumberBox(value: Binding(get: { x.wrappedValue.percent ?? 100 }, set: { x.wrappedValue.percent = $0 }), range: AppProfile.percents, step: 1)
                Text(watts > 0 ? "% = \(watts * (v.percent ?? 100) / 100) W" : "%").monospacedDigit().frame(width: 84, alignment: .leading)
            }
            row("Highest GPU clock", on: Binding(get: { v.maxMHz != nil }, set: { x.wrappedValue.maxMHz = $0 ? 2600 : nil }), off: "no limit") {
                Slider(value: Binding(get: { Double(x.wrappedValue.maxMHz ?? 2600) }, set: { x.wrappedValue.maxMHz = Int($0.rounded()) }), in: 1000...3500)
                NumberBox(value: Binding(get: { x.wrappedValue.maxMHz ?? 2600 }, set: { x.wrappedValue.maxMHz = $0 }), range: AppProfile.clocks, step: 1)
                Text("MHz").frame(width: 84, alignment: .leading)
            }
            HStack {
                Text("Busy boost").frame(width: 150, alignment: .leading)
                Picker("Busy boost", selection: x.boost) {
                    Text("As saved").tag(Int?.none)
                    ForEach([BoostMode.off, .smart, .always]) { Text($0.name).tag(Int?.some($0.rawValue)) }
                }.pickerStyle(.segmented).labelsHidden()
            }
        }
    }
    private func row<C: View>(_ name: String, on: Binding<Bool>, off: String, @ViewBuilder _ content: () -> C) -> some View {
        HStack(spacing: 10) {
            Toggle(name, isOn: on).frame(width: 150, alignment: .leading)
            if on.wrappedValue { content() } else { Text(off).foregroundStyle(.secondary); Spacer() }
        }
    }
    private func candidates(_ v: AppProfile) -> [AppRule] {
        var out: [AppRule] = []
        for a in NSWorkspace.shared.runningApplications where a.activationPolicy == .regular && a.processIdentifier != ProcessInfo.processInfo.processIdentifier {
            let r = AppRule(a)
            if !v.apps.contains(r) && !out.contains(r) { out.append(r) }
        }
        return out.sorted { $0.name.localizedCaseInsensitiveCompare($1.name) == .orderedAscending }
    }
    private func choose(_ x: Binding<AppProfile>) {
        let o = NSOpenPanel()
        o.allowedContentTypes = [.application]; o.directoryURL = URL(fileURLWithPath: "/Applications"); o.allowsMultipleSelection = false
        guard o.runModal() == .OK, let u = o.url else { return }
        let b = Bundle(url: u)
        let name = (b?.object(forInfoDictionaryKey: "CFBundleDisplayName") as? String) ?? (b?.object(forInfoDictionaryKey: "CFBundleName") as? String) ?? u.deletingPathExtension().lastPathComponent
        let r = AppRule(bundleID: b?.bundleIdentifier, name: name, path: u.path)
        if !x.wrappedValue.apps.contains(r) { x.wrappedValue.apps.append(r) }
    }
}
