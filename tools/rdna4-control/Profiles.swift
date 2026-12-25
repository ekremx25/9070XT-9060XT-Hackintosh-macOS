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
    private static var lastFront: pid_t = 0
    struct Item { let pid: pid_t; let names: [String]; let front: Bool }

    static func apps() -> [Item] {
        // this app's own window or panel in front is no change of what the user works with: the app before it counts
        if let f = NSWorkspace.shared.frontmostApplication?.processIdentifier, f != getpid() { lastFront = f }
        let front = lastFront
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
        var title: String { self == .process ? T("A process is running") : T("An app is in front") }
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
    var name = T("New profile")
    var percent: Int? = nil      // of the card's own power limit; nil = as in Default
    var maxMHz: Int? = nil       // nil = no limit
    var boost: Int? = nil        // BoostMode; nil = as in Default
    var matchAll = false         // all rules, else any of them
    var rules: [ProfileRule] = []
    var nvramValue: String { "\(percent ?? 0):\(maxMHz ?? 0):\(boost.map { String($0) } ?? "-")" }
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

/// 1.8.1: an app with its own busy boost, without a profile: while it runs its mode is in force, afterwards the saved one again.
struct BoostApp: Codable, Hashable, Identifiable {
    var id = UUID()
    var name = ""
    var mode = BoostMode.smart.rawValue
}

/// One numbered slot of the driver: a profile, a busy boost for an app, or both together.
struct Slot: Equatable {
    var profile: UUID?
    var boost: Int?
    var text: String
    /// The profiles in their order, then what the apps with their own busy boost and the menu bar need: each used mode alone and with the profiles.
    static func all(_ profiles: [AppProfile], _ apps: [BoostApp], _ quick: [Int]) -> [Slot] {
        var out = profiles.map { Slot(profile: $0.id, boost: nil, text: $0.nvramValue) }
        var modes: [Int] = quick.filter { BoostMode(rawValue: $0) != nil }
        for a in apps where BoostMode(rawValue: a.mode) != nil && !modes.contains(a.mode) { modes.append(a.mode) }
        for m in modes { out.append(Slot(profile: nil, boost: m, text: "0:0:\(m)")) }
        for p in profiles {
            for m in modes where p.boost != m && (p.boost == nil || quick.contains(m)) { var q = p; q.boost = m; out.append(Slot(profile: p.id, boost: m, text: q.nvramValue)) }
        }
        return Array(out.prefix(AppProfile.most))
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
    struct File: Codable { var autoSwitch: Bool = true; var chosen: UUID? = nil; var profiles: [AppProfile] = []; var boosts: [BoostApp]? = nil; var quick: [Int]? = nil; var quickBoost: Int? = nil }

    @Published var saved: [AppProfile] = []
    @Published var edited: [AppProfile] = []
    @Published var boosts: [BoostApp] = []      // apps with their own busy boost, saved at once
    @Published var quickBoost: Int? = nil       // the busy boost chosen in the menu bar, before everything else; nil = "Auto"
    private var quickModes: [Int] = []          // the modes that were chosen there once: their slots are saved, choosing them again needs no password
    @Published var autoSwitch = true
    @Published var chosen: UUID? = nil       // the profile in force without automatic switching; nil = Default
    @Published var shown: UUID? = nil        // the profile the pages show; nil = Default
    @Published var answer: ProfileAnswer? = nil
    @Published var inNVRAM = ""
    @Published var message: String? = nil
    @Published var atLogin = false
    @Published var askedSlot = 0
    @Published var dialog: ProfileDialog? = nil      // the window over the pages: new profile, rename, rules
    private var askedAt = Date.distantPast
    private var observers: [NSObjectProtocol] = []
    private var timer: Timer?
    private var activity: NSObjectProtocol?

    private static let url: URL = FileManager.default.homeDirectoryForCurrentUser.appendingPathComponent("Library/Application Support/RDNA4 Control/profiles.json")

    init() {
        if let d = try? Data(contentsOf: Self.url), let f = try? JSONDecoder().decode(File.self, from: d) {
            saved = Array(f.profiles.prefix(AppProfile.most)).map { $0.checked }
            autoSwitch = f.autoSwitch; chosen = f.chosen; boosts = f.boosts ?? []
            quickModes = f.quick ?? []; quickBoost = f.quickBoost
        }
        edited = saved
        if !autoSwitch { shown = chosen }
        startAtLogin()
        refresh()
        for n in [NSWorkspace.didLaunchApplicationNotification, NSWorkspace.didTerminateApplicationNotification, NSWorkspace.didActivateApplicationNotification] {
            observers.append(NSWorkspace.shared.notificationCenter.addObserver(forName: n, object: nil, queue: .main) { [weak self] _ in
                Task { @MainActor in self?.look() }
            })
        }
        timer = Timer.scheduledTimer(withTimeInterval: 3, repeats: true) { [weak self] _ in Task { @MainActor in self?.refresh(); self?.look() } }
        look()
        // open -a "RDNA4 Control" --args -addDaily YES : the same as the button in the panel (for a script; it is asked for the password as well)
        if UserDefaults.standard.bool(forKey: "addDaily") {
            Task { @MainActor [weak self] in try? await Task.sleep(nanoseconds: 1_500_000_000); self?.addDaily() }
        }
    }

    var supported: Bool { answer != nil }
    private func slots(_ list: [AppProfile]) -> [Slot] { Slot.all(list, boosts, quickModes) }
    private func text(_ list: [AppProfile]) -> String { slots(list).map { $0.text }.joined(separator: ",") }
    var dirty: Bool { edited != saved || text(edited) != inNVRAM }
    /// The driver's slots are the saved list in its order; as long as the two differ no number means anything.
    private var usable: Bool { supported && !(saved.isEmpty && boosts.isEmpty && quickModes.isEmpty) && text(saved) == inNVRAM }
    private var slotNow: Slot? {
        guard let a = answer, a.inForce, usable else { return nil }
        let all = slots(saved)
        return all.indices.contains(a.slot - 1) ? all[a.slot - 1] : nil
    }
    var running: AppProfile? { slotNow?.profile.flatMap { id in saved.first { $0.id == id } } }
    /// The mode an app of the list or the menu bar has put in force, nil = none has.
    var boostByApp: BoostMode? { slotNow?.boost.flatMap { BoostMode(rawValue: $0) } }
    var shownProfile: AppProfile? { shown.flatMap { id in edited.first { $0.id == id } } }
    var shownName: String { shownProfile?.name ?? T("Default") }

    func refresh() {
        let a = Driver.bringupProperty("Navi48,Profile").flatMap { ProfileAnswer($0) }
        if a != answer { answer = a }
        let n = Driver.nvram("navi48-profiles") ?? ""
        if n != inNVRAM { inNVRAM = n }
    }

    /// The slot that should be in force now; 0 = the Default settings.
    private func wanted() -> Int {
        let apps = Processes.apps()
        var cached: [Processes.Item]? = nil
        let all: () -> [Processes.Item] = { if let c = cached { return c }; let c = Processes.everything(); cached = c; return c }
        let profile: AppProfile? = autoSwitch ? saved.first { $0.fits(apps: apps, all: all) } : saved.first { $0.id == chosen }
        var mode: Int? = quickBoost      // the menu bar first, then a profile's own busy boost, then the list of apps
        if mode == nil, profile?.boost == nil {
            for b in boosts {
                var rule = ProfileRule(); rule.name = b.name
                if rule.fits(apps: apps, all: all) { mode = b.mode; break }
            }
        }
        if mode == profile?.boost { mode = nil }
        let slots = self.slots(saved)
        if let i = slots.firstIndex(where: { $0.profile == profile?.id && $0.boost == mode }) { return i + 1 }
        if let id = profile?.id, let i = slots.firstIndex(where: { $0.profile == id }) { return i + 1 }      // no room for both: the profile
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
    func addApp(_ id: UUID, _ name: String) {
        guard !name.isEmpty else { return }
        change(id) { x in
            guard !x.rules.contains(where: { $0.name == name }) else { return }
            var rule = ProfileRule(); rule.name = name; x.rules.append(rule)
        }
        saveIfFree()
    }
    func removeRule(_ id: UUID, _ rule: UUID) { change(id) { x in x.rules.removeAll { $0.id == rule } }; saveIfFree() }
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
    func saveIfFree() { if text(edited.map { $0.checked }) == inNVRAM { save() } }

    // ---- the menu bar: nothing here asks for a password once the values are saved ----
    /// nil = Default. By hand: automatic switching goes off until "Automatic" is chosen.
    func choose(_ id: UUID?) { autoSwitch = false; chosen = id; shown = id; write(); look() }
    func chooseAutomatic() { autoSwitch = true; write(); look() }
    func setQuickBoost(_ mode: Int?) {
        if let mode, !quickModes.contains(mode) {
            quickModes.append(mode)
            if text(saved) != inNVRAM, !saveKeepingEdits() { quickModes.removeAll { $0 == mode }; return }
        }
        quickBoost = mode
        write(); look()
    }
    static var readyMade: [(name: String, percent: Int)] { [(T("Eco"), 70), (T("Medium"), 85), (T("Turbo"), 110)] }
    var missingModes: [(name: String, percent: Int)] {
        let room = AppProfile.most - saved.count
        return Array(Self.readyMade.filter { x in !saved.contains { $0.percent == x.percent && $0.maxMHz == nil } }.prefix(max(room, 0)))
    }
    func addModes() {
        let new = missingModes.map { AppProfile(name: $0.name, percent: $0.percent) }, before = saved, kept = edited
        guard !new.isEmpty else { return }
        edited = before + new
        if save() { edited = kept + new } else { edited = kept }
    }
    /// 1.14.0: for daily work. Everyday apps need no 3 GHz: what the card draws above its idle there comes from short bursts at the highest clock and voltage.
    /// Only while one of these is in front, so a game gets the user's own settings as soon as it comes to the front. Those that are on this Mac go into the rules.
    static let dailyMHz = 1500
    private static let dailyApps = ["com.apple.Safari", "com.google.Chrome", "org.mozilla.firefox", "com.microsoft.edgemac", "com.brave.Browser", "company.thebrowser.Browser",
        "com.operasoftware.Opera", "com.vivaldi.Vivaldi", "com.apple.finder", "com.apple.mail", "com.apple.MobileSMS", "com.apple.Notes", "com.apple.iCal", "com.apple.Preview",
        "com.apple.TextEdit", "com.apple.Terminal", "com.apple.systempreferences", "com.apple.Music", "com.spotify.client", "net.whatsapp.WhatsApp", "ru.keepcoder.Telegram",
        "com.hnc.Discord", "com.anthropic.claudefordesktop", "com.openai.chat", "com.microsoft.VSCode"]
    var canAddDaily: Bool { saved.count < AppProfile.most && !saved.contains { $0.name == T("Daily") || $0.maxMHz == Self.dailyMHz } }
    func addDaily() {
        guard canAddDaily else { return }
        var x = AppProfile(name: T("Daily"), percent: AppProfile.percents.lowerBound, maxMHz: Self.dailyMHz)
        for id in Self.dailyApps {
            guard let url = NSWorkspace.shared.urlForApplication(withBundleIdentifier: id) else { continue }
            var rule = ProfileRule(); rule.kind = .front; rule.name = url.deletingPathExtension().lastPathComponent; x.rules.append(rule)
        }
        let before = saved, kept = edited
        edited = before + [x]      // the last one: a profile whose own app runs comes first
        guard save() else { edited = kept; return }
        edited = kept + [x]
        chooseAutomatic()
    }
    /// The driver has a change it cannot send yet.
    var waitsForCard: Bool { answer.map { $0.text.hasPrefix("waiting") && !$0.text.contains("starting") && !$0.text.contains("not ready") } ?? false }
    /// Saves what the driver needs without the changes of the profiles that are still being edited.
    private func saveKeepingEdits() -> Bool {
        let kept = edited
        edited = saved
        let ok = save()
        edited = kept
        return ok
    }

    // ---- apps with their own busy boost: every change is saved at once; the password is asked for only when the list uses other modes than before ----
    func addBoost(_ name: String, mode: BoostMode) {
        guard !name.isEmpty, !boosts.contains(where: { $0.name == name }) else { return }
        storeBoosts(boosts + [BoostApp(name: name, mode: mode.rawValue)])
    }
    func setBoost(_ id: UUID, _ mode: Int) { storeBoosts(boosts.map { b -> BoostApp in var c = b; if c.id == id { c.mode = mode }; return c }) }
    func removeBoost(_ id: UUID) { storeBoosts(boosts.filter { $0.id != id }) }
    private func storeBoosts(_ list: [BoostApp]) {
        let before = boosts
        boosts = list
        if !saveKeepingEdits() { boosts = before }
    }

    @discardableResult func save() -> Bool {
        let list = edited.map { $0.checked }, text = self.text(list)
        message = nil
        if text != inNVRAM {
            let set = text.isEmpty ? "( /usr/sbin/nvram -d navi48-profiles 2>/dev/null || /usr/bin/true )" : "/usr/sbin/nvram navi48-profiles=\(text)"
            if let err = Driver.runAsAdmin([set, "/usr/sbin/nvram navi48-profiles-run=0"], prompt: T("RDNA4 Control will save the settings profiles.")) {
                message = err.contains("-128") || err.lowercased().contains("cancel") ? T("Cancelled, nothing changed.") : T("Could not save: {0}", err)
                return false
            }
            _ = Driver.applyLive("profile:0"); askedSlot = 0
            _ = Driver.applyLive("profiles")
        }
        saved = list; edited = list
        if let c = chosen, !saved.contains(where: { $0.id == c }) { chosen = nil }
        refresh()
        message = write() ? T("Saved.") : T("The values are saved, but the names and rules could not be written.")
        look()
        return true
    }
    @discardableResult private func write() -> Bool {
        do {
            try FileManager.default.createDirectory(at: Self.url.deletingLastPathComponent(), withIntermediateDirectories: true)
            try JSONEncoder().encode(File(autoSwitch: autoSwitch, chosen: chosen, profiles: saved, boosts: boosts, quick: quickModes, quickBoost: quickBoost)).write(to: Self.url, options: .atomic)
            return true
        } catch { return false }
    }
    func export(_ x: AppProfile) {
        let s = NSSavePanel()
        s.nameFieldStringValue = "\(x.name).json"; s.allowedContentTypes = [.json]
        guard s.runModal() == .OK, let u = s.url else { return }
        do { try JSONEncoder().encode(x).write(to: u, options: .atomic) } catch { message = T("Could not write the file: {0}", error.localizedDescription) }
    }
    func importFile() {
        guard edited.count < AppProfile.most else { return }
        let o = NSOpenPanel()
        o.allowedContentTypes = [.json]; o.allowsMultipleSelection = false
        guard o.runModal() == .OK, let u = o.url else { return }
        guard let d = try? Data(contentsOf: u), let x = try? JSONDecoder().decode(AppProfile.self, from: d) else { message = T("This file is not a profile of RDNA4 Control."); return }
        var y = x.checked; y.id = UUID()
        edited.append(y); shown = y.id
    }
    /// RDNA4 Control opens at login unless that was switched off here; in System Settings it stays as chosen there (requiresApproval). An update of the app can
    /// lose the entry, so every start looks.
    private func startAtLogin() {
        let wanted = UserDefaults.standard.object(forKey: "openAtLogin") as? Bool ?? true
        let status = SMAppService.mainApp.status
        if wanted, status != .enabled, status != .requiresApproval { try? SMAppService.mainApp.register() }
        atLogin = SMAppService.mainApp.status == .enabled
    }
    func setAtLogin(_ on: Bool) {
        UserDefaults.standard.set(on, forKey: "openAtLogin")
        if on, SMAppService.mainApp.status == .requiresApproval { SMAppService.openSystemSettingsLoginItems(); return }
        do {
            if on { try SMAppService.mainApp.register() } else { try SMAppService.mainApp.unregister() }
            message = nil
        } catch { message = T("macOS did not change the login item: {0}", error.localizedDescription) }
        atLogin = SMAppService.mainApp.status == .enabled
    }
}

/// The app lives in the menu bar: no Dock icon (LSUIElement) unless its window is open. Started as a login item only the menu bar item shows. When it
/// ends, the card goes back to the Default settings.
final class AppDelegate: NSObject, NSApplicationDelegate {
    private static func windows() -> [NSWindow] { NSApp.windows.filter { $0.canBecomeMain && ($0.isVisible || $0.isMiniaturized) } }
    func applicationDidFinishLaunching(_ notification: Notification) {
        let e = NSAppleEventManager.shared().currentAppleEvent
        // 'oapp' with 'prdt' = 'lgit': launched as a login item (AERegistry.h)
        let atLogin = e?.eventID == 0x6f617070 && e?.paramDescriptor(forKeyword: 0x70726474)?.enumCodeValue == 0x6c676974
        NotificationCenter.default.addObserver(self, selector: #selector(windowCloses(_:)), name: NSWindow.willCloseNotification, object: nil)
        Task { @MainActor in
            if atLogin { for w in AppDelegate.windows() { w.close() } } else { AppDelegate.showInDock() }
        }
    }
    @objc private func windowCloses(_ n: Notification) {
        guard let w = n.object as? NSWindow, w.canBecomeMain else { return }
        Task { @MainActor in if AppDelegate.windows().isEmpty { NSApp.setActivationPolicy(.accessory) } }
    }
    @MainActor static func showInDock() {
        NSApp.setActivationPolicy(.regular)
        NSApp.activate(ignoringOtherApps: true)
    }
    /// Brings the window forward; false = there is none, the caller opens one.
    @MainActor static func raiseWindow() -> Bool {
        showInDock()
        guard let w = windows().first else { return false }
        w.deminiaturize(nil); w.makeKeyAndOrderFront(nil)
        return true
    }
    func applicationShouldHandleReopen(_ sender: NSApplication, hasVisibleWindows flag: Bool) -> Bool { AppDelegate.showInDock(); return true }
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
    @EnvironmentObject var m: Model
    @EnvironmentObject var p: ProfileModel
    @State private var open = false
    @State private var confirmAbove = false

    var body: some View {
        HStack(spacing: 12) {
            Text(T("Profile")).foregroundStyle(.secondary)
            Button { open = true } label: {
                HStack { Text(p.shownName).lineLimit(1); Spacer(); Image(systemName: "chevron.down").font(.caption) }.frame(width: 180)
            }
            .popover(isPresented: $open, arrowEdge: .bottom) { ProfilePicker(show: show).environmentObject(p) }
            Label(status, systemImage: p.running == nil ? "circle" : "checkmark.circle.fill").font(.callout).lineLimit(1)
                .foregroundStyle(p.running == nil ? Color.secondary : Color.green)
            Spacer()
            if let text = p.message { Text(text).font(.caption).foregroundStyle(.secondary).lineLimit(1) }
            if p.dirty {
                Button(T("Revert")) { p.revert() }.disabled(p.edited == p.saved)
                Button(T("Save profiles")) { if p.edited.contains(where: { ($0.percent ?? 0) > 100 }) { confirmAbove = true } else { p.save() } }.buttonStyle(.borderedProminent)
            }
        }
        .padding(.horizontal).padding(.vertical, 8)
        .background(.bar)
        .sheet(item: $p.dialog) { d in
            switch d {
            case .create: NewProfileDialog { id in show(.rules(id)) }.environmentObject(p)
            case .rename(let id): RenameProfileDialog(id: id).environmentObject(p)
            case .rules(let id): ProfileRulesDialog(id: id).environmentObject(p)
            }
        }
        .confirmationDialog(T("Save a power limit above 100 %?"), isPresented: $confirmAbove) {
            Button(T("Save it"), role: .destructive) { p.save() }
            Button(T("Cancel"), role: .cancel) {}
        } message: { Text(T("The card gets hotter and louder in that profile. It stays inside the card's own limits.")) }
    }
    /// One window at a time: the popover (or the sheet before) closes first.
    private func show(_ d: ProfileDialog?) {
        open = false; p.dialog = nil
        guard let d else { return }
        Task { @MainActor in try? await Task.sleep(nanoseconds: 350_000_000); p.dialog = d }
    }
    private static func words(_ x: AppProfile, _ watts: Int, _ standard: Int) -> String {
        let percent = x.percent ?? standard
        var out = [watts > 0 ? T("power limit {0} W", watts * percent / 100) : T("power {0} %", percent)]
        if let v = x.maxMHz { out.append(T("GPU clock up to {0} MHz", v)) }
        if let b = x.boost.flatMap({ BoostMode(rawValue: $0) }) { out.append(T("busy boost {0}", b.name.lowercased())) }
        return out.joined(separator: ", ")
    }
    private var status: String {
        guard let a = p.answer else { return "" }
        if let r = p.running {      // English shows the driver's own words
            return T("In force: {0} ({1})", r.name, AppLanguage.now == .en ? a.text.replacingOccurrences(of: "in force: ", with: "") : Self.words(r, m.tune.watts, 100 - m.tuneSaved.pptCut))
        }
        if let b = p.boostByApp { return p.quickBoost == nil ? T("In force: Default, busy boost {0} for a running app", b.name.lowercased()) : T("In force: Default, busy boost {0} from the menu bar", b.name.lowercased()) }
        if a.slot == 0 { return a.inForce || a.text.hasPrefix("ready") ? T("In force: Default") : T("Default: {0}", T(a.text)) }
        return T(a.text)
    }
}

struct ProfilePicker: View {
    @EnvironmentObject var p: ProfileModel
    let show: (ProfileDialog?) -> Void

    var body: some View {
        VStack(alignment: .leading, spacing: 10) {
            Text(T("Settings Profile")).font(.headline).frame(maxWidth: .infinity)
            Toggle(T("Switch automatically"), isOn: Binding(get: { p.autoSwitch }, set: { p.setAutoSwitch($0) })).toggleStyle(.checkbox)
            VStack(spacing: 4) {
                row(nil, T("Default"))
                ForEach(p.edited) { x in row(x, x.name) }
            }
            HStack {
                Button { show(.create) } label: { Image(systemName: "plus").frame(maxWidth: .infinity) }.help(T("Add new profile")).disabled(p.edited.count >= AppProfile.most)
                Button { show(nil); p.importFile() } label: { Image(systemName: "folder").frame(maxWidth: .infinity) }.help(T("Import profile from file")).disabled(p.edited.count >= AppProfile.most)
            }
            Divider()
            Toggle(T("Open RDNA4 Control at login"), isOn: Binding(get: { p.atLogin }, set: { p.setAtLogin($0) })).toggleStyle(.checkbox)
                .help(T("Profiles switch only while RDNA4 Control runs. Opened at login it shows in the menu bar only."))
        }
        .padding(14).frame(width: 290)
    }
    private func row(_ x: AppProfile?, _ name: String) -> some View {
        HStack(spacing: 6) {
            Button { p.select(x?.id) } label: {
                HStack(spacing: 6) {
                    Image(systemName: "checkmark").opacity(active(x) ? 1 : 0).frame(width: 14)
                    Text(name.isEmpty ? T("Unnamed") : name).lineLimit(1)
                    Spacer()
                }.contentShape(Rectangle())
            }.buttonStyle(.plain)
            if let x {
                Menu {
                    Button(T("Rename Profile")) { show(.rename(x.id)) }
                    Button(T("Edit Rules")) { show(.rules(x.id)) }
                    Button(T("Move up")) { p.move(x.id, by: -1) }
                    Button(T("Move down")) { p.move(x.id, by: 1) }
                    Button(T("Export to File")) { show(nil); p.export(x) }
                    Divider()
                    Button(T("Delete Profile"), role: .destructive) { p.delete(x.id) }
                } label: { Image(systemName: "line.3.horizontal") }.menuStyle(.borderlessButton).menuIndicator(.hidden).fixedSize()
            }
        }
        .padding(8)
        .background(RoundedRectangle(cornerRadius: 8).fill(p.shown == x?.id ? Color.accentColor.opacity(0.18) : Color.gray.opacity(0.10)))
    }
    private func active(_ x: AppProfile?) -> Bool { p.running?.id == x?.id }
}

/// Under the busy boost of the OC page: apps that bring their own mode, without a profile.
struct BoostApps: View {
    @EnvironmentObject var p: ProfileModel
    @State private var choosing = false
    var body: some View {
        HStack(alignment: .top) {
            Text(T("For apps:")).frame(width: 110, alignment: .leading)
            VStack(alignment: .leading, spacing: 6) {
                ForEach(p.boosts) { b in
                    HStack {
                        Text(b.name).lineLimit(1).frame(width: 200, alignment: .leading)
                        Picker("", selection: Binding(get: { b.mode }, set: { v in p.setBoost(b.id, v) })) {
                            ForEach([BoostMode.off, .smart, .always]) { Text($0.name).tag($0.rawValue) }
                        }.pickerStyle(.segmented).labelsHidden().fixedSize()
                        Button { p.removeBoost(b.id) } label: { Image(systemName: "minus") }.help(T("Remove this app"))
                    }
                }
                HStack(spacing: 10) {
                    Button { choosing = true } label: { Label(T("Add an app"), systemImage: "plus") }
                        .popover(isPresented: $choosing, arrowEdge: .bottom) {
                            // the administrator dialog comes after the list has closed
                            AppPicker { n in choosing = false; Task { @MainActor in try? await Task.sleep(nanoseconds: 300_000_000); p.addBoost(n, mode: .smart) } }
                        }
                    Text(p.boosts.isEmpty ? T("An app here has its own busy boost while it runs, without a profile.") : T("In force while the app runs; a profile's own busy boost comes first."))
                        .font(.caption).foregroundStyle(.secondary)
                }
            }
            Spacer()
        }
    }
}

struct AppEntry: Identifiable, Hashable, Sendable {
    let name: String      // the bundle's file name: one of the names a running app is known by (Processes.apps)
    let path: String
    var id: String { path }
}

/// The apps on this Mac: the Applications folders and the games of every Steam library. Read when the list opens, away from the window's thread.
@MainActor
final class InstalledApps: ObservableObject {
    static let shared = InstalledApps()
    @Published var entries: [AppEntry] = []
    @Published var loading = false

    func load() {
        guard !loading else { return }
        loading = true
        Task { @MainActor in
            let found = await Task.detached(priority: .userInitiated) { InstalledApps.scan() }.value
            self.entries = found
            self.loading = false
        }
    }
    nonisolated static func scan() -> [AppEntry] {
        let fm = FileManager.default, home = fm.homeDirectoryForCurrentUser
        var roots: [(url: URL, depth: Int)] = [
            (URL(fileURLWithPath: "/Applications"), 3), (home.appendingPathComponent("Applications"), 3), (URL(fileURLWithPath: "/System/Applications"), 2),
        ]
        for library in steamLibraries(home) { roots.append((library.appendingPathComponent("steamapps/common"), 3)) }
        var byName: [String: AppEntry] = [:]
        func look(_ folder: URL, _ depth: Int) {
            guard let items = try? fm.contentsOfDirectory(at: folder, includingPropertiesForKeys: [.isDirectoryKey], options: [.skipsHiddenFiles]) else { return }
            for u in items {
                if u.pathExtension.lowercased() == "app" {
                    let name = u.deletingPathExtension().lastPathComponent
                    if byName[name.lowercased()] == nil { byName[name.lowercased()] = AppEntry(name: name, path: u.path) }
                } else if depth > 1, (try? u.resourceValues(forKeys: [.isDirectoryKey]))?.isDirectory == true {
                    look(u, depth - 1)
                }
            }
        }
        for r in roots { look(r.url, r.depth) }
        return byName.values.sorted { $0.name.localizedCaseInsensitiveCompare($1.name) == .orderedAscending }
    }
    /// Steam's own folder and the libraries on other disks (steamapps/libraryfolders.vdf: lines  "path"  "/Volumes/Games/SteamLibrary").
    nonisolated private static func steamLibraries(_ home: URL) -> [URL] {
        let own = home.appendingPathComponent("Library/Application Support/Steam")
        var out = [own]
        guard let text = try? String(contentsOf: own.appendingPathComponent("steamapps/libraryfolders.vdf"), encoding: .utf8) else { return out }
        for line in text.split(separator: "\n") {
            let parts = line.components(separatedBy: "\"")
            if parts.count >= 5, parts[1] == "path" {
                let u = URL(fileURLWithPath: parts[3])
                if !out.contains(where: { $0.path == u.path }) { out.append(u) }
            }
        }
        return out
    }
}

/// A list to search: what runs now first, then every app on this Mac.
struct AppPicker: View {
    let pick: (String) -> Void
    @ObservedObject private var installed = InstalledApps.shared
    @State private var search = ""
    @State private var running: [AppEntry] = []
    init(pick: @escaping (String) -> Void) { self.pick = pick }

    var body: some View {
        VStack(alignment: .leading, spacing: 8) {
            TextField(T("Search"), text: $search).textFieldStyle(.roundedBorder)
            ScrollView {
                LazyVStack(alignment: .leading, spacing: 2) {
                    part(T("Running now"), running)
                    part(T("On this Mac"), installed.entries.filter { e in !running.contains { $0.name.lowercased() == e.name.lowercased() } })
                    if installed.loading { ProgressView().controlSize(.small).padding(6) }
                }
            }
            Button(T("Browse…")) { if let n = Self.choose() { pick(n) } }
        }
        .padding(12).frame(width: 340, height: 420)
        .onAppear { running = Self.runningNow(); installed.load() }
    }
    @ViewBuilder private func part(_ title: String, _ all: [AppEntry]) -> some View {
        let shown = search.isEmpty ? all : all.filter { $0.name.localizedCaseInsensitiveContains(search) }
        if !shown.isEmpty {
            Text(title).font(.caption).foregroundStyle(.secondary).padding(.top, 6)
            ForEach(shown) { e in
                Button { pick(e.name) } label: {
                    HStack(spacing: 8) {
                        Image(nsImage: NSWorkspace.shared.icon(forFile: e.path)).resizable().frame(width: 20, height: 20)
                        Text(e.name).lineLimit(1)
                        Spacer()
                    }.padding(.vertical, 3).contentShape(Rectangle())
                }.buttonStyle(.plain)
            }
        }
    }
    private static func runningNow() -> [AppEntry] {
        let own = ProcessInfo.processInfo.processIdentifier
        var out: [AppEntry] = []
        for a in NSWorkspace.shared.runningApplications where a.activationPolicy == .regular && a.processIdentifier != own {
            guard let name = a.localizedName else { continue }
            if !out.contains(where: { $0.name == name }) { out.append(AppEntry(name: name, path: (a.bundleURL ?? a.executableURL)?.path ?? "/" + name)) }
        }
        return out.sorted { $0.name.localizedCaseInsensitiveCompare($1.name) == .orderedAscending }
    }
    static func choose() -> String? {
        let o = NSOpenPanel()
        o.allowedContentTypes = [.application, .unixExecutable]; o.directoryURL = URL(fileURLWithPath: "/Applications"); o.allowsMultipleSelection = false
        guard o.runModal() == .OK, let u = o.url else { return nil }
        return u.pathExtension.lowercased() == "app" ? u.deletingPathExtension().lastPathComponent : u.lastPathComponent      // a plain program is known by its file name
    }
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
            Text(T("Create Profile")).font(.headline)
            TextField(T("Name"), text: $name).textFieldStyle(.roundedBorder)
            Picker(T("Copy settings from:"), selection: $base) {
                Text(T("Default")).tag(UUID?.none)
                ForEach(p.edited) { Text($0.name).tag(UUID?.some($0.id)) }
            }
            HStack {
                Spacer()
                Button(T("Cancel")) { dismiss() }.keyboardShortcut(.cancelAction)
                Button(T("Create")) { let id = p.create(name.trimmingCharacters(in: .whitespaces), from: base); dismiss(); done(id) }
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
            Text(T("Rename Profile")).font(.headline)
            TextField(T("Name"), text: $name).textFieldStyle(.roundedBorder)
            HStack {
                Spacer()
                Button(T("Cancel")) { dismiss() }.keyboardShortcut(.cancelAction)
                Button(T("Rename")) { p.change(id) { $0.name = name.trimmingCharacters(in: .whitespaces) }; p.saveIfFree(); dismiss() }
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
            Text(T("Activate profile '{0}' when:", draft.name)).font(.headline)
            Picker("", selection: $draft.matchAll) {
                Text(T("Any of the following rules are matched")).tag(false)
                Text(T("All of the following rules are matched")).tag(true)
            }.pickerStyle(.radioGroup).labelsHidden()
            HStack {
                Text(T("Profile Rules")).font(.headline)
                Spacer()
                Button { draft.rules.append(ProfileRule()) } label: { Image(systemName: "plus") }.help(T("Add a rule"))
            }
            ScrollView {
                VStack(spacing: 8) {
                    if draft.rules.isEmpty { Text(T("No rule yet: this profile never starts by itself.")).foregroundStyle(.secondary).frame(maxWidth: .infinity, alignment: .leading) }
                    ForEach(draft.rules) { r in RuleRow(rule: binding(r)) { draft.rules.removeAll { $0.id == r.id } } }
                }
            }.frame(minHeight: 120, maxHeight: 260)
            Label(p.autoSwitch ? (matches ? T("The rules are matched now.") : T("The rules are not matched now.")) : T("Automatic profile switching is currently disabled."),
                  systemImage: p.autoSwitch && matches ? "checkmark.circle.fill" : "minus.circle").foregroundStyle(p.autoSwitch && matches ? Color.green : Color.secondary)
            HStack {
                Spacer()
                Button(T("Cancel")) { dismiss() }.keyboardShortcut(.cancelAction)
                Button(T("Save")) {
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
    @State private var choosing = false
    init(rule: Binding<ProfileRule>, remove: @escaping () -> Void) { _rule = rule; self.remove = remove }
    var body: some View {
        VStack(alignment: .leading, spacing: 8) {
            HStack {
                Picker("", selection: $rule.kind) { ForEach(ProfileRule.Kind.allCases) { Text($0.title).tag($0) } }.labelsHidden().fixedSize()
                Spacer()
                Button(action: remove) { Image(systemName: "minus") }.help(T("Remove Rule"))
            }
            HStack {
                Text(T("Process Name:")).frame(width: 170, alignment: .leading)
                TextField("Euro Truck Simulator 2", text: $rule.name).textFieldStyle(.roundedBorder)
                Button { choosing = true } label: { Image(systemName: "list.bullet") }.help(T("Choose from the apps on this Mac"))
                    .popover(isPresented: $choosing, arrowEdge: .trailing) { AppPicker { n in rule.name = n; choosing = false } }
            }
            HStack {
                Toggle(T("Arguments Contain:"), isOn: $rule.filterArguments).toggleStyle(.checkbox).lineLimit(1).frame(width: 170, alignment: .leading)
                TextField("", text: $rule.arguments).textFieldStyle(.roundedBorder).disabled(!rule.filterArguments)
            }
        }
        .padding(10).background(RoundedRectangle(cornerRadius: 8).fill(Color.gray.opacity(0.10)))
    }
}

/// The OC page while a profile is shown: the same page as Default's, with the apps of the profile on top. What the card takes only at a start is shown
/// at Default's value and locked.
struct ProfileSettings: View {
    @EnvironmentObject var m: Model
    @EnvironmentObject var p: ProfileModel
    let profile: AppProfile
    @State private var choosing = false
    @State private var confirmAbove = false
    init(profile: AppProfile) { self.profile = profile }

    private var standard: Int { 100 - m.tuneSaved.pptCut }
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
            performance
            clocks
            buttons
        }
        .confirmationDialog(T("Save a power limit above 100 %?"), isPresented: $confirmAbove) {
            Button(T("Save it"), role: .destructive) { p.save() }
            Button(T("Cancel"), role: .cancel) {}
        } message: { Text(T("The card gets hotter and louder in that profile. It stays inside the card's own limits.")) }
    }

    // ---- which apps start it ----
    @ViewBuilder private var apps: some View {
        title(T("Apps"))
        if profile.rules.isEmpty { Text(T("No app yet: add the games that start this profile.")).foregroundStyle(.orange) }
        ForEach(profile.rules) { r in
            HStack(spacing: 10) {
                Button { p.removeRule(profile.id, r.id) } label: { Image(systemName: "minus") }.help(T("Remove this app"))
                Text(r.name.isEmpty ? T("(no name)") : r.name)
                Text(r.kind == .front ? T("while it is in front") : T("while it runs")).font(.caption).foregroundStyle(.secondary)
                Spacer()
            }
        }
        HStack(spacing: 10) {
            Button { choosing = true } label: { Label(T("Add an app"), systemImage: "plus") }
                .popover(isPresented: $choosing, arrowEdge: .bottom) { AppPicker { n in choosing = false; p.addApp(profile.id, n) } }
            Button(T("Browse…")) { if let n = AppPicker.choose() { p.addApp(profile.id, n) } }
            Button(T("Edit Rules…")) { p.dialog = .rules(profile.id) }
            if !p.autoSwitch { Text(T("Switch automatically is off (Profile menu): apps do not start profiles.")).font(.caption).foregroundStyle(.orange) }
        }
    }

    // ---- the same page as Default's ----
    @ViewBuilder private var power: some View {
        let watts = m.tune.watts, percent = profile.percent ?? standard
        title(T("Power usage limit"))
        HStack(spacing: 12) {
            Text(watts > 0 ? "\(watts * percent / 100)/\(watts * 110 / 100) W" : "\(percent) %").monospacedDigit().frame(width: 110, alignment: .leading)
            Slider(value: Binding(get: { Double(percent) }, set: { put($0) { x, v in x.percent = v } }), in: 70...110)
            NumberBox(value: Binding(get: { percent }, set: { v in p.change(profile.id) { $0.percent = v } }), range: AppProfile.percents, step: 1)
            Text("%").foregroundStyle(.secondary)
            Button(T("Default")) { p.change(profile.id) { $0.percent = nil } }.disabled(profile.percent == nil)
        }
    }
    @ViewBuilder private var performance: some View {
        let mode = Self.modes.firstIndex { $0.percent == profile.percent } ?? -1
        title(T("Performance"))
        HStack {
            Text(T("Mode:")).frame(width: 110, alignment: .leading)
            Picker(T("Mode"), selection: Binding(get: { mode }, set: { i in if Self.modes.indices.contains(i) { p.change(profile.id) { $0.percent = Self.modes[i].percent } } })) {
                ForEach(Self.modes.indices, id: \.self) { Text(Self.modes[$0].name).tag($0) }
            }.pickerStyle(.segmented).labelsHidden()
        }
        Text(mode >= 0 ? Self.modes[mode].note : T("Your own values: {0}.", words(profile))).font(.callout).foregroundStyle(.secondary)
        HStack {
            Text(T("Busy boost:")).frame(width: 110, alignment: .leading)
            Picker(T("Busy boost"), selection: Binding(get: { profile.boost }, set: { v in p.change(profile.id) { $0.boost = v } })) {
                Text(T("As Default")).tag(Int?.none)
                ForEach([BoostMode.off, .smart, .always]) { Text($0.name).tag(Int?.some($0.rawValue)) }
            }.pickerStyle(.segmented).labelsHidden()
        }
    }
    @ViewBuilder private var clocks: some View {
        let t = m.tune
        title(T("Clockspeed and Voltage"))
        Text(T("The GPU clock changes at once with the profile. VRAM clock and voltage are Default's in every profile: the card takes them only while it starts."))
            .font(.callout).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
        HStack(spacing: 12) {
            Text(T("Maximum GPU Clock (MHz)")).frame(width: 230, alignment: .leading)
            Slider(value: Binding(get: { Double(profile.maxMHz ?? 3500) }, set: { put($0) { x, v in x.maxMHz = v } }), in: 1000...3500)
            NumberBox(value: Binding(get: { profile.maxMHz ?? 3500 }, set: { v in p.change(profile.id) { $0.maxMHz = v } }), range: AppProfile.clocks, step: 1)
            Button(T("No limit")) { p.change(profile.id) { $0.maxMHz = nil } }.disabled(profile.maxMHz == nil)
        }
        if t.memStock > 0 { locked(T("Maximum VRAM Clock (MHz)"), 2 * (t.memStock + t.inForce.memUp), 2 * t.memStock, 2 * (t.memStock + max(t.memRoom, 1))) }
        locked(T("GPU voltage offset (mV)"), -t.inForce.uvMv, -max(t.maxUv, 1), 0)
    }
    private func locked(_ name: String, _ value: Int, _ from: Int, _ to: Int) -> some View {
        HStack(spacing: 12) {
            Text(name).frame(width: 230, alignment: .leading)
            Slider(value: .constant(Double(min(max(value, from), to))), in: Double(from)...Double(to)).disabled(true)
            Text("\(value)").monospacedDigit().frame(width: 60, alignment: .trailing)
            Label(T("Default"), systemImage: "lock").font(.caption)
        }.foregroundStyle(.secondary)
    }
    private var buttons: some View {
        let old = p.saved.first { $0.id == profile.id }
        return HStack {
            Button(T("Reset"), role: .destructive) { p.change(profile.id) { $0.percent = nil; $0.maxMHz = nil; $0.boost = nil } }.tint(.red)
                .disabled(profile.percent == nil && profile.maxMHz == nil && profile.boost == nil)
            Text(T("{0} · saved: {1}", p.running?.id == profile.id ? T("In force now") : T("Not in force now"), old.map { words($0) } ?? T("not yet"))).font(.caption).foregroundStyle(.secondary)
            Spacer()
            Button(T("Revert")) { p.revert() }.disabled(p.edited == p.saved)
            Button(T("Save")) { if (profile.percent ?? 0) > 100 { confirmAbove = true } else { p.save() } }.buttonStyle(.borderedProminent).disabled(!p.dirty)
        }
    }

    private func words(_ x: AppProfile) -> String {
        var out: [String] = []
        if let v = x.percent { out.append(T("power {0} %", v)) }
        if let v = x.maxMHz { out.append(T("GPU clock up to {0} MHz", v)) }
        if let b = x.boost.flatMap({ BoostMode(rawValue: $0) }) { out.append(T("busy boost {0}", b.name.lowercased())) }
        return out.isEmpty ? T("as Default") : out.joined(separator: ", ")
    }
    private func put(_ v: Double, _ edit: (inout AppProfile, Int) -> Void) {
        p.change(profile.id) { x in edit(&x, Int(v.rounded())) }
    }
    private func title(_ s: String) -> some View { Text(s).font(.title3.bold()).padding(.top, 4) }
}
