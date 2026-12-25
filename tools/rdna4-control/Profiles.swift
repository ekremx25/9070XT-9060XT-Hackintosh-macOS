// Profiles.swift - settings profiles (kernel driver 0.1.203): a power limit, a highest GPU clock and the busy boost that switch by themselves when a game
// starts, and back when it ends. The idea, the layout (the Profile button, "Switch automatically", Edit Rules with any / all) and the rules (the first
// profile in the list that fits wins) are LACT's (https://github.com/ilya-zlobintsev/LACT, MIT); the code is this project's.
//
// The values are saved in NVRAM (navi48-profiles, macOS asks for the administrator's password); the driver is only told the number of a saved profile
// ("Navi48,Apply" = "profile:N") and goes back to the Default settings when nobody asks for 100 s. Names and rules stay in
// ~/Library/Application Support/RDNA4 Control/profiles.json. Voltage, VRAM clock and fan are the same in every profile: the card takes them at a start only.
import SwiftUI
import AppKit
import Darwin
import ServiceManagement
import UniformTypeIdentifiers

/// What runs now, by every name a person may know it by.
enum Processes {
    struct Item { let pid: pid_t; let names: [String]; let front: Bool }

    static func apps() -> [Item] {
        let front = NSWorkspace.shared.frontmostApplication?.processIdentifier
        return NSWorkspace.shared.runningApplications.filter { !$0.isTerminated }.map { a -> Item in
            let names: [String?] = [a.localizedName, a.executableURL?.lastPathComponent, a.bundleURL?.lastPathComponent, a.bundleURL?.deletingPathExtension().lastPathComponent, a.bundleIdentifier]
            return Item(pid: a.processIdentifier, names: names.compactMap { $0 }, front: a.processIdentifier == front)
        }
    }
    /// Programs without a window of their own as well: the kernel's list, names cut to 16 characters there.
    static func everything() -> [Item] {
        var mib: [Int32] = [CTL_KERN, KERN_PROC, KERN_PROC_ALL, 0]
        var size = 0
        let one = MemoryLayout<kinfo_proc>.stride
        guard sysctl(&mib, 3, nil, &size, nil, 0) == 0, size > 0 else { return [] }
        var list = [kinfo_proc](repeating: kinfo_proc(), count: size / one + 32)
        size = list.count * one
        guard sysctl(&mib, 3, &list, &size, nil, 0) == 0 else { return [] }
        return list.prefix(size / one).map { info -> Item in
            var comm = info.kp_proc.p_comm
            let name = withUnsafeBytes(of: &comm) { raw in String(decoding: raw.prefix(while: { $0 != 0 }), as: UTF8.self) }
            return Item(pid: info.kp_proc.p_pid, names: [name], front: false)
        }
    }
    /// The command line of a process of this user; "" for anyone else's.
    static func arguments(_ pid: pid_t) -> String {
        var mib: [Int32] = [CTL_KERN, KERN_PROCARGS2, pid]
        var size = 0
        guard sysctl(&mib, 3, nil, &size, nil, 0) == 0, size > 4 else { return "" }
        var b = [UInt8](repeating: 0, count: size)
        guard sysctl(&mib, 3, &b, &size, nil, 0) == 0, size > 4 else { return "" }
        let count = Int(b[0]) | (Int(b[1]) << 8)
        var i = 4
        while i < size && b[i] != 0 { i += 1 }      // the program's path
        while i < size && b[i] == 0 { i += 1 }
        var out: [String] = []
        while i < size && out.count < count {
            var j = i
            while j < size && b[j] != 0 { j += 1 }
            out.append(String(decoding: b[i..<j], as: UTF8.self))
            i = j + 1
        }
        return out.joined(separator: " ")
    }
}

struct ProfileRule: Codable, Hashable, Identifiable {
    enum Kind: String, Codable, CaseIterable, Identifiable {
        case process, front
        var id: String { rawValue }
        var title: String { self == .process ? "A process is running" : "An app is in front" }
    }
    var id = UUID()
    var kind = Kind.process
    var name = ""
    var filterArguments = false
    var arguments = ""

    private func named(_ item: Processes.Item) -> Bool {
        let wanted = name.trimmingCharacters(in: .whitespaces).lowercased()
        guard !wanted.isEmpty else { return false }
        return item.names.contains { n in let l = n.lowercased(); return l == wanted || (wanted.utf8.count > 16 && l.utf8.count == 16 && wanted.hasPrefix(l)) }
    }
    func fits(apps: [Processes.Item], all: () -> [Processes.Item]) -> Bool {
        func ok(_ item: Processes.Item) -> Bool {
            guard named(item) else { return false }
            return !filterArguments || arguments.isEmpty || Processes.arguments(item.pid).localizedCaseInsensitiveContains(arguments)
        }
        if kind == .front { return apps.contains { $0.front && ok($0) } }
        return apps.contains { ok($0) } || all().contains { ok($0) }
    }
}

struct AppProfile: Codable, Identifiable, Equatable {
    static let most = 8, percents = 70...110, clocks = 1000...3500
    var id = UUID()
    var name = "New profile"
    var percent: Int? = nil      // of the card's own power limit; nil = as in Default
    var maxMHz: Int? = nil       // nil = no limit
    var boost: Int? = nil        // BoostMode; nil = as in Default
    var matchAll = false         // all rules, else any of them
    var rules: [ProfileRule] = []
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
    func fits(apps: [Processes.Item], all: () -> [Processes.Item]) -> Bool {
        guard !rules.isEmpty else { return false }
        return matchAll ? rules.allSatisfy { $0.fits(apps: apps, all: all) } : rules.contains { $0.fits(apps: apps, all: all) }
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
    struct File: Codable { var autoSwitch: Bool = true; var chosen: UUID? = nil; var profiles: [AppProfile] = [] }

    @Published var saved: [AppProfile] = []
    @Published var edited: [AppProfile] = []
    @Published var autoSwitch = true
    @Published var chosen: UUID? = nil       // the profile in force without automatic switching; nil = Default
    @Published var shown: UUID? = nil        // the profile the pages show; nil = Default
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
            saved = Array(f.profiles.prefix(AppProfile.most)).map { $0.checked }
            autoSwitch = f.autoSwitch; chosen = f.chosen
        }
        edited = saved
        if !autoSwitch { shown = chosen }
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
    var running: AppProfile? {
        guard let a = answer, a.inForce, usable, saved.indices.contains(a.slot - 1) else { return nil }
        return saved[a.slot - 1]
    }
    var shownProfile: AppProfile? { shown.flatMap { id in edited.first { $0.id == id } } }
    var shownName: String { shownProfile?.name ?? "Default" }

    func refresh() {
        let a = Driver.bringupProperty("Navi48,Profile").flatMap { ProfileAnswer($0) }
        if a != answer { answer = a }
        let n = Driver.nvram("navi48-profiles") ?? ""
        if n != inNVRAM { inNVRAM = n }
    }

    /// The slot that should be in force now; 0 = the Default settings.
    private func wanted() -> Int {
        guard autoSwitch else {
            guard let id = chosen, let i = saved.firstIndex(where: { $0.id == id }) else { return 0 }
            return i + 1
        }
        guard saved.contains(where: { !$0.rules.isEmpty }) else { return 0 }
        let apps = Processes.apps()
        var cached: [Processes.Item]? = nil
        let all: () -> [Processes.Item] = { if let c = cached { return c }; let c = Processes.everything(); cached = c; return c }
        for (i, p) in saved.enumerated() where p.fits(apps: apps, all: all) { return i + 1 }
        return 0
    }
    func matchesNow(_ x: AppProfile) -> Bool { x.fits(apps: Processes.apps(), all: { Processes.everything() }) }

    /// The driver takes a profile back when nobody asks for it for 100 s: macOS must not slow this app's timer down while one is in force.
    private func stayAwake(_ on: Bool) {
        if on, activity == nil { activity = ProcessInfo.processInfo.beginActivity(options: .userInitiatedAllowingIdleSystemSleep, reason: "a settings profile is in force") }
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

    // ---- the Profile button ----
    func setAutoSwitch(_ on: Bool) {
        autoSwitch = on
        if !on { chosen = shown }
        write(); look()
    }
    /// Without automatic switching a click puts the profile in force; with it, it only opens the profile on the pages.
    func select(_ id: UUID?) {
        shown = id
        if !autoSwitch { chosen = id; write(); look() }
    }
    func create(_ name: String, from base: UUID?) -> UUID {
        var x = edited.first { $0.id == base } ?? AppProfile()
        x.id = UUID(); x.name = name; x.rules = []
        edited.append(x); shown = x.id
        return x.id
    }
    func change(_ id: UUID, _ edit: (inout AppProfile) -> Void) {
        guard let i = edited.firstIndex(where: { $0.id == id }) else { return }
        edit(&edited[i])
    }
    func delete(_ id: UUID) {
        edited.removeAll { $0.id == id }
        if shown == id { shown = nil }
    }
    func move(_ id: UUID, by d: Int) {
        guard let i = edited.firstIndex(where: { $0.id == id }), edited.indices.contains(i + d) else { return }
        edited.swapAt(i, i + d)
    }
    func revert() {
        edited = saved
        if shownProfile == nil { shown = nil }
    }
    /// Names and rules alone need no password: nothing the driver reads changes.
    func saveIfFree() { if AppProfile.nvramText(edited.map { $0.checked }) == inNVRAM { save() } }

    func save() {
        let list = edited.map { $0.checked }, text = AppProfile.nvramText(list)
        message = nil
        if text != inNVRAM {
            let set = text.isEmpty ? "( /usr/sbin/nvram -d navi48-profiles 2>/dev/null || /usr/bin/true )" : "/usr/sbin/nvram navi48-profiles=\(text)"
            if let err = Driver.runAsAdmin([set, "/usr/sbin/nvram navi48-profiles-run=0"], prompt: "RDNA4 Control will save the settings profiles.") {
                message = err.contains("-128") || err.lowercased().contains("cancel") ? "Cancelled, nothing changed." : "Could not save: \(err)"
                return
            }
            _ = Driver.applyLive("profile:0"); askedSlot = 0
            _ = Driver.applyLive("profiles")
        }
        saved = list; edited = list
        if let c = chosen, !saved.contains(where: { $0.id == c }) { chosen = nil }
        refresh()
        message = write() ? "Saved." : "The values are saved, but the names and rules could not be written."
        look()
    }
    @discardableResult private func write() -> Bool {
        do {
            try FileManager.default.createDirectory(at: Self.url.deletingLastPathComponent(), withIntermediateDirectories: true)
            try JSONEncoder().encode(File(autoSwitch: autoSwitch, chosen: chosen, profiles: saved)).write(to: Self.url, options: .atomic)
            return true
        } catch { return false }
    }
    func export(_ x: AppProfile) {
        let s = NSSavePanel()
        s.nameFieldStringValue = "\(x.name).json"; s.allowedContentTypes = [.json]
        guard s.runModal() == .OK, let u = s.url else { return }
        do { try JSONEncoder().encode(x).write(to: u, options: .atomic) } catch { message = "Could not write the file: \(error.localizedDescription)" }
    }
    func importFile() {
        guard edited.count < AppProfile.most else { return }
        let o = NSOpenPanel()
        o.allowedContentTypes = [.json]; o.allowsMultipleSelection = false
        guard o.runModal() == .OK, let u = o.url else { return }
        guard let d = try? Data(contentsOf: u), let x = try? JSONDecoder().decode(AppProfile.self, from: d) else { message = "This file is not a profile of RDNA4 Control."; return }
        var y = x.checked; y.id = UUID()
        edited.append(y); shown = y.id
    }
    func setAtLogin(_ on: Bool) {
        do {
            if on { try SMAppService.mainApp.register() } else { try SMAppService.mainApp.unregister() }
            message = nil
        } catch { message = "macOS did not change the login item: \(error.localizedDescription)" }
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

enum ProfileDialog: Identifiable {
    case create, rename(UUID), rules(UUID)
    var id: String {
        switch self {
        case .create: return "create"
        case .rename(let u): return "rename " + u.uuidString
        case .rules(let u): return "rules " + u.uuidString
        }
    }
}

/// The line above the pages: which profile they show, which one is in force.
struct ProfileBar: View {
    @EnvironmentObject var p: ProfileModel
    @State private var open = false
    @State private var dialog: ProfileDialog? = nil
    @State private var confirmAbove = false

    var body: some View {
        HStack(spacing: 12) {
            Text("Profile").foregroundStyle(.secondary)
            Button { open = true } label: {
                HStack { Text(p.shownName).lineLimit(1); Spacer(); Image(systemName: "chevron.down").font(.caption) }.frame(width: 180)
            }
            .popover(isPresented: $open, arrowEdge: .bottom) { ProfilePicker(show: show).environmentObject(p) }
            Label(status, systemImage: p.running == nil ? "circle" : "checkmark.circle.fill").font(.callout).lineLimit(1)
                .foregroundStyle(p.running == nil ? Color.secondary : Color.green)
            Spacer()
            if let m = p.message { Text(m).font(.caption).foregroundStyle(.secondary).lineLimit(1) }
            if p.dirty {
                Button("Revert") { p.revert() }.disabled(p.edited == p.saved)
                Button("Save profiles") { if p.edited.contains(where: { ($0.percent ?? 0) > 100 }) { confirmAbove = true } else { p.save() } }.buttonStyle(.borderedProminent)
            }
        }
        .padding(.horizontal).padding(.vertical, 8)
        .background(.bar)
        .sheet(item: $dialog) { d in
            switch d {
            case .create: NewProfileDialog { id in show(.rules(id)) }.environmentObject(p)
            case .rename(let id): RenameProfileDialog(id: id).environmentObject(p)
            case .rules(let id): ProfileRulesDialog(id: id).environmentObject(p)
            }
        }
        .confirmationDialog("Save a power limit above 100 %?", isPresented: $confirmAbove) {
            Button("Save it", role: .destructive) { p.save() }
            Button("Cancel", role: .cancel) {}
        } message: { Text("The card gets hotter and louder in that profile. It stays inside the card's own limits.") }
    }
    /// One window at a time: the popover (or the sheet before) closes first.
    private func show(_ d: ProfileDialog?) {
        open = false; dialog = nil
        guard let d else { return }
        Task { @MainActor in try? await Task.sleep(nanoseconds: 350_000_000); dialog = d }
    }
    private var status: String {
        guard let a = p.answer else { return "" }
        if let r = p.running { return "In force: \(r.name) (\(a.text.replacingOccurrences(of: "in force: ", with: "")))" }
        if a.slot == 0 { return a.inForce || a.text.hasPrefix("ready") ? "In force: Default" : "Default: \(a.text)" }
        return "\(p.saved.indices.contains(a.slot - 1) ? p.saved[a.slot - 1].name : "Profile \(a.slot)"): \(a.text)"
    }
}

struct ProfilePicker: View {
    @EnvironmentObject var p: ProfileModel
    let show: (ProfileDialog?) -> Void

    var body: some View {
        VStack(alignment: .leading, spacing: 10) {
            Text("Settings Profile").font(.headline).frame(maxWidth: .infinity)
            Toggle("Switch automatically", isOn: Binding(get: { p.autoSwitch }, set: { p.setAutoSwitch($0) })).toggleStyle(.checkbox)
            VStack(spacing: 4) {
                row(nil, "Default")
                ForEach(p.edited) { x in row(x, x.name) }
            }
            HStack {
                Button { show(.create) } label: { Image(systemName: "plus").frame(maxWidth: .infinity) }.help("Add new profile").disabled(p.edited.count >= AppProfile.most)
                Button { show(nil); p.importFile() } label: { Image(systemName: "folder").frame(maxWidth: .infinity) }.help("Import profile from file").disabled(p.edited.count >= AppProfile.most)
            }
            Divider()
            Toggle("Open RDNA4 Control at login", isOn: Binding(get: { p.atLogin }, set: { p.setAtLogin($0) })).toggleStyle(.checkbox)
                .help("Profiles switch only while RDNA4 Control runs. Opened at login it shows in the menu bar only.")
        }
        .padding(14).frame(width: 290)
    }
    private func row(_ x: AppProfile?, _ name: String) -> some View {
        HStack(spacing: 6) {
            Button { p.select(x?.id) } label: {
                HStack(spacing: 6) {
                    Image(systemName: "checkmark").opacity(active(x) ? 1 : 0).frame(width: 14)
                    Text(name.isEmpty ? "Unnamed" : name).lineLimit(1)
                    Spacer()
                }.contentShape(Rectangle())
            }.buttonStyle(.plain)
            if let x {
                Menu {
                    Button("Rename Profile") { show(.rename(x.id)) }
                    Button("Edit Rules") { show(.rules(x.id)) }
                    Button("Move up") { p.move(x.id, by: -1) }
                    Button("Move down") { p.move(x.id, by: 1) }
                    Button("Export to File") { show(nil); p.export(x) }
                    Divider()
                    Button("Delete Profile", role: .destructive) { p.delete(x.id) }
                } label: { Image(systemName: "line.3.horizontal") }.menuStyle(.borderlessButton).menuIndicator(.hidden).fixedSize()
            }
        }
        .padding(8)
        .background(RoundedRectangle(cornerRadius: 8).fill(p.shown == x?.id ? Color.accentColor.opacity(0.18) : Color.gray.opacity(0.10)))
    }
    private func active(_ x: AppProfile?) -> Bool { p.running?.id == x?.id }
}

struct NewProfileDialog: View {
    @EnvironmentObject var p: ProfileModel
    @Environment(\.dismiss) private var dismiss
    let done: (UUID) -> Void
    @State private var name = ""
    @State private var base: UUID? = nil
    init(done: @escaping (UUID) -> Void) { self.done = done }
    var body: some View {
        VStack(alignment: .leading, spacing: 14) {
            Text("Create Profile").font(.headline)
            TextField("Name", text: $name).textFieldStyle(.roundedBorder)
            Picker("Copy settings from:", selection: $base) {
                Text("Default").tag(UUID?.none)
                ForEach(p.edited) { Text($0.name).tag(UUID?.some($0.id)) }
            }
            HStack {
                Spacer()
                Button("Cancel") { dismiss() }.keyboardShortcut(.cancelAction)
                Button("Create") { let id = p.create(name.trimmingCharacters(in: .whitespaces), from: base); dismiss(); done(id) }
                    .keyboardShortcut(.defaultAction).disabled(name.trimmingCharacters(in: .whitespaces).isEmpty)
            }
        }.padding(20).frame(width: 400)
    }
}

struct RenameProfileDialog: View {
    @EnvironmentObject var p: ProfileModel
    @Environment(\.dismiss) private var dismiss
    let id: UUID
    @State private var name = ""
    init(id: UUID) { self.id = id }
    var body: some View {
        VStack(alignment: .leading, spacing: 14) {
            Text("Rename Profile").font(.headline)
            TextField("Name", text: $name).textFieldStyle(.roundedBorder)
            HStack {
                Spacer()
                Button("Cancel") { dismiss() }.keyboardShortcut(.cancelAction)
                Button("Rename") { p.change(id) { $0.name = name.trimmingCharacters(in: .whitespaces) }; p.saveIfFree(); dismiss() }
                    .keyboardShortcut(.defaultAction).disabled(name.trimmingCharacters(in: .whitespaces).isEmpty)
            }
        }.padding(20).frame(width: 400)
        .onAppear { name = p.edited.first { $0.id == id }?.name ?? "" }
    }
}

struct ProfileRulesDialog: View {
    @EnvironmentObject var p: ProfileModel
    @Environment(\.dismiss) private var dismiss
    let id: UUID
    @State private var draft = AppProfile()
    @State private var matches = false
    private let clock = Timer.publish(every: 1, on: .main, in: .common).autoconnect()
    init(id: UUID) { self.id = id }

    var body: some View {
        VStack(alignment: .leading, spacing: 14) {
            Text("Activate profile '\(draft.name)' when:").font(.headline)
            Picker("", selection: $draft.matchAll) {
                Text("Any of the following rules are matched").tag(false)
                Text("All of the following rules are matched").tag(true)
            }.pickerStyle(.radioGroup).labelsHidden()
            HStack {
                Text("Profile Rules").font(.headline)
                Spacer()
                Button { draft.rules.append(ProfileRule()) } label: { Image(systemName: "plus") }.help("Add a rule")
            }
            ScrollView {
                VStack(spacing: 8) {
                    if draft.rules.isEmpty { Text("No rule yet: this profile never starts by itself.").foregroundStyle(.secondary).frame(maxWidth: .infinity, alignment: .leading) }
                    ForEach(draft.rules) { r in RuleRow(rule: binding(r)) { draft.rules.removeAll { $0.id == r.id } } }
                }
            }.frame(minHeight: 120, maxHeight: 260)
            Label(p.autoSwitch ? (matches ? "The rules are matched now." : "The rules are not matched now.") : "Automatic profile switching is currently disabled.",
                  systemImage: p.autoSwitch && matches ? "checkmark.circle.fill" : "minus.circle").foregroundStyle(p.autoSwitch && matches ? Color.green : Color.secondary)
            HStack {
                Spacer()
                Button("Cancel") { dismiss() }.keyboardShortcut(.cancelAction)
                Button("Save") {
                    let d = draft
                    p.change(id) { $0.rules = d.rules.filter { !$0.name.trimmingCharacters(in: .whitespaces).isEmpty }; $0.matchAll = d.matchAll }
                    p.saveIfFree(); dismiss()
                }.buttonStyle(.borderedProminent)
            }
        }
        .padding(20).frame(width: 600)
        .onAppear {
            draft = p.edited.first { $0.id == id } ?? AppProfile()
            if draft.rules.isEmpty { draft.rules = [ProfileRule()] }
            matches = p.matchesNow(draft)
        }
        .onReceive(clock) { _ in matches = p.matchesNow(draft) }
    }
    private func binding(_ r: ProfileRule) -> Binding<ProfileRule> {
        Binding(get: { draft.rules.first { $0.id == r.id } ?? r }, set: { v in if let i = draft.rules.firstIndex(where: { $0.id == r.id }) { draft.rules[i] = v } })
    }
}

struct RuleRow: View {
    @Binding var rule: ProfileRule
    let remove: () -> Void
    var body: some View {
        VStack(alignment: .leading, spacing: 8) {
            HStack {
                Picker("", selection: $rule.kind) { ForEach(ProfileRule.Kind.allCases) { Text($0.title).tag($0) } }.labelsHidden().fixedSize()
                Spacer()
                Button(action: remove) { Image(systemName: "minus") }.help("Remove Rule")
            }
            HStack {
                Text("Process Name:").frame(width: 140, alignment: .leading)
                TextField("Euro Truck Simulator 2", text: $rule.name).textFieldStyle(.roundedBorder)
                Menu {
                    ForEach(names(), id: \.self) { n in Button(n) { rule.name = n } }
                } label: { Image(systemName: "list.bullet") }.fixedSize().help("Choose from the apps that run now")
            }
            HStack {
                Toggle("Arguments Contain:", isOn: $rule.filterArguments).toggleStyle(.checkbox).frame(width: 140, alignment: .leading)
                TextField("", text: $rule.arguments).textFieldStyle(.roundedBorder).disabled(!rule.filterArguments)
            }
        }
        .padding(10).background(RoundedRectangle(cornerRadius: 8).fill(Color.gray.opacity(0.10)))
    }
    private func names() -> [String] {
        let own = ProcessInfo.processInfo.processIdentifier
        let all = NSWorkspace.shared.runningApplications.filter { $0.activationPolicy == .regular && $0.processIdentifier != own }.compactMap { $0.localizedName }
        return Array(Set(all)).sorted { $0.localizedCaseInsensitiveCompare($1) == .orderedAscending }
    }
}

/// The OC page while a profile is shown: the settings a profile can hold, and the ones it shares with Default.
struct ProfileSettings: View {
    @EnvironmentObject var m: Model
    @EnvironmentObject var p: ProfileModel
    let profile: AppProfile
    private var standard: Int { 100 - m.tuneSaved.pptCut }
    var body: some View {
        let watts = m.tune.watts, percent = profile.percent ?? standard
        VStack(alignment: .leading, spacing: 14) {
            title("Power usage limit")
            HStack(spacing: 12) {
                Text(watts > 0 ? "\(watts * percent / 100)/\(watts * 110 / 100) W" : "\(percent) %").monospacedDigit().frame(width: 110, alignment: .leading)
                Slider(value: Binding(get: { Double(percent) }, set: { put($0) { x, v in x.percent = v } }), in: 70...110)
                NumberBox(value: Binding(get: { percent }, set: { v in p.change(profile.id) { $0.percent = v } }), range: AppProfile.percents, step: 1)
                Text("%").foregroundStyle(.secondary)
                Button("Default") { p.change(profile.id) { $0.percent = nil } }.disabled(profile.percent == nil)
            }
            title("Performance")
            HStack {
                Text("Busy boost:").frame(width: 110, alignment: .leading)
                Picker("Busy boost", selection: Binding(get: { profile.boost }, set: { v in p.change(profile.id) { $0.boost = v } })) {
                    Text("As Default").tag(Int?.none)
                    ForEach([BoostMode.off, .smart, .always]) { Text($0.name).tag(Int?.some($0.rawValue)) }
                }.pickerStyle(.segmented).labelsHidden()
            }
            title("Clockspeed and Voltage")
            HStack(spacing: 12) {
                Text("Maximum GPU Clock (MHz)").frame(width: 230, alignment: .leading)
                Slider(value: Binding(get: { Double(profile.maxMHz ?? 3500) }, set: { put($0) { x, v in x.maxMHz = v } }), in: 1000...3500)
                NumberBox(value: Binding(get: { profile.maxMHz ?? 3500 }, set: { v in p.change(profile.id) { $0.maxMHz = v } }), range: AppProfile.clocks, step: 1)
                Button("No limit") { p.change(profile.id) { $0.maxMHz = nil } }.disabled(profile.maxMHz == nil)
            }
            shared("GPU voltage offset (mV)", m.tune.inForce.uvMv == 0 ? "0" : "−\(m.tune.inForce.uvMv)")
            shared("Maximum VRAM Clock (MHz)", m.tune.memStock > 0 ? "\(2 * (m.tune.memStock + m.tune.inForce.memUp))" : "stock")
            Text("Voltage, VRAM clock and fan come from the Default profile: the card takes them only while it starts. Everything above changes at once when the profile does; press Save profiles at the top.")
                .font(.caption).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
        }
    }
    private func put(_ v: Double, _ edit: (inout AppProfile, Int) -> Void) {
        p.change(profile.id) { x in edit(&x, Int(v.rounded())) }
    }
    private func title(_ s: String) -> some View { Text(s).font(.title3.bold()).padding(.top, 4) }
    private func shared(_ name: String, _ value: String) -> some View {
        HStack(spacing: 12) {
            Text(name).frame(width: 230, alignment: .leading)
            Text(value).monospacedDigit()
            Text("same in every profile").font(.caption)
            Spacer()
        }.foregroundStyle(.secondary)
    }
}
