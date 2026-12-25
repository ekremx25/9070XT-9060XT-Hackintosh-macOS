// Look.swift - the parts the window is made of: a dark window, sections with a title and a button, cards with rows of name, slider and number.
// The arrangement follows the window of LACT (github.com/ilya-zlobintsev/LACT, the Linux GPU control application, MIT); it is written anew in SwiftUI,
// none of LACT's code is used.
import SwiftUI
import AppKit

enum Look {
    static let window = Color(red: 0.125, green: 0.125, blue: 0.133)
    static let side = Color(red: 0.165, green: 0.165, blue: 0.176)
    static let card = Color(red: 0.196, green: 0.196, blue: 0.208)
    static let control = Color(red: 0.275, green: 0.275, blue: 0.286)
    static let groove = Color(red: 0.335, green: 0.335, blue: 0.350)
    static let chosen = Color(red: 0.455, green: 0.455, blue: 0.480)
    static let line = Color.white.opacity(0.08)
    static let blue = Color(red: 0.208, green: 0.518, blue: 0.894)
    static let red = Color(red: 1.0, green: 0.576, blue: 0.549)
    static let amber = Color(red: 0.86, green: 0.67, blue: 0.33)
}

struct SoftButton: ButtonStyle {
    enum Kind { case plain, main, danger }
    var kind = Kind.plain
    var wide = false
    func makeBody(configuration: Configuration) -> some View {
        SoftFace(label: configuration.label, pressed: configuration.isPressed, kind: kind, wide: wide)
    }
}
private struct SoftFace<Label: View>: View {
    let label: Label
    let pressed: Bool
    let kind: SoftButton.Kind
    let wide: Bool
    @Environment(\.isEnabled) var enabled
    @State var over = false
    var body: some View {
        label
            .font(.system(size: 13, weight: .semibold)).lineLimit(1)
            .foregroundStyle(kind == .danger ? Look.red : Color.white)
            .padding(.horizontal, 13)
            .frame(maxWidth: wide ? CGFloat.infinity : nil)
            .frame(height: wide ? 34 : 30)
            .background(RoundedRectangle(cornerRadius: 8).fill(fill))
            .overlay(RoundedRectangle(cornerRadius: 8).fill(Color.white.opacity(pressed ? 0.14 : over && enabled ? 0.07 : 0)))
            .opacity(enabled ? 1 : 0.45)
            .contentShape(Rectangle())
            .onHover { over = $0 }
    }
    private var fill: Color {
        switch kind {
        case .plain: return Look.control
        case .main: return Look.blue
        case .danger: return Color(red: 0.30, green: 0.185, blue: 0.20)
        }
    }
}

/// The frames of the Video page.
struct CardBox: GroupBoxStyle {
    func makeBody(configuration: Configuration) -> some View {
        VStack(alignment: .leading, spacing: 10) {
            configuration.label.font(.system(size: 15, weight: .bold))
            configuration.content
        }.padding(14).frame(maxWidth: .infinity, alignment: .leading).cardBack()
    }
}

extension View {
    func cardBack() -> some View { background(RoundedRectangle(cornerRadius: 12).fill(Look.card)) }
    func rowSpace() -> some View { padding(.horizontal, 14).padding(.vertical, 9).frame(maxWidth: .infinity, minHeight: 52, alignment: .leading) }
    func small() -> some View { font(.system(size: 11.5)).foregroundStyle(.secondary) }
}

/// A page that scrolls; in a very wide window its content keeps a width that reads well.
struct Scrolled<Content: View>: View {
    private let content: Content
    init(@ViewBuilder content: () -> Content) { self.content = content() }
    var body: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 22) { content }
                .padding(.bottom, 24).pageWidth()
        }
    }
}
extension View {
    func pageWidth() -> some View { padding(.horizontal, 22).frame(maxWidth: 1400).frame(maxWidth: .infinity) }
}

/// A section: its title, on the right its buttons, under it a line of warning if there is one, then the cards.
struct Part<Side: View, Content: View>: View {
    private let title: String, note: String, side: Side, content: Content
    init(_ title: String, note: String = "", @ViewBuilder side: () -> Side, @ViewBuilder content: () -> Content) {
        self.title = title; self.note = note; self.side = side(); self.content = content()
    }
    var body: some View {
        VStack(alignment: .leading, spacing: 10) {
            HStack(spacing: 8) {
                Text(title).font(.system(size: 17, weight: .bold))
                Spacer(minLength: 8)
                side
            }.frame(minHeight: 30)
            if !note.isEmpty { Text(note).font(.system(size: 13)).foregroundStyle(Look.amber).fixedSize(horizontal: false, vertical: true) }
            content
        }
    }
}
extension Part where Side == EmptyView {
    init(_ title: String, note: String = "", @ViewBuilder content: () -> Content) {
        self.init(title, note: note, side: { EmptyView() }, content: content)
    }
}

/// A card of rows.
struct Rows<Content: View>: View {
    private let content: Content
    init(@ViewBuilder content: () -> Content) { self.content = content() }
    var body: some View { VStack(alignment: .leading, spacing: 0) { content }.frame(maxWidth: .infinity, alignment: .leading).cardBack() }
}
struct RowLine: View {
    var body: some View { Rectangle().fill(Look.line).frame(height: 1) }
}
struct RowName: View {
    let name: String
    let note: String
    var body: some View {
        VStack(alignment: .leading, spacing: 1) {
            Text(name).font(.system(size: 14)).lineLimit(1).minimumScaleFactor(0.75)
            if !note.isEmpty { Text(note).small().monospacedDigit().lineLimit(2) }
        }.frame(width: 236, alignment: .leading)
    }
}

/// Values in two columns on one card.
struct TwoColumns<Content: View>: View {
    private let content: Content
    init(@ViewBuilder content: () -> Content) { self.content = content() }
    var body: some View {
        LazyVGrid(columns: [GridItem(.flexible(), spacing: 26, alignment: .topLeading), GridItem(.flexible(), alignment: .topLeading)], alignment: .leading, spacing: 12) { content }
            .padding(14).cardBack()
    }
}
struct Cell: View {
    let name: String
    let value: String
    var tint = Color.primary
    var body: some View {
        VStack(alignment: .leading, spacing: 2) {
            Text(name).font(.system(size: 12)).foregroundStyle(.secondary).lineLimit(1)
            Text(value).font(.system(size: 14, weight: .bold)).monospacedDigit().foregroundStyle(tint).lineLimit(2).textSelection(.enabled)
        }.frame(maxWidth: .infinity, alignment: .leading)
    }
}
/// A value with a bar: how much of `full` it is.
struct Level: View {
    let name: String
    let value: String
    let part: Double?
    var tint = Look.blue
    init(_ name: String, _ value: String, _ now: Double?, of full: Double, tint: Color = Look.blue) {
        self.name = name; self.value = value; self.tint = tint
        part = now.flatMap { full > 0 ? min(max($0 / full, 0), 1) : nil }
    }
    var body: some View {
        VStack(alignment: .leading, spacing: 2) {
            Text(name).font(.system(size: 12)).foregroundStyle(.secondary).lineLimit(1)
            HStack(spacing: 8) {
                Text(value).font(.system(size: 14, weight: .bold)).monospacedDigit().lineLimit(1).minimumScaleFactor(0.7).frame(width: 92, alignment: .leading)
                GeometryReader { g in
                    ZStack(alignment: .leading) {
                        Rectangle().fill(Look.groove)
                        Rectangle().fill(tint).frame(width: g.size.width * CGFloat(part ?? 0))
                    }.clipShape(RoundedRectangle(cornerRadius: 5))
                }.frame(height: 18)
            }
        }
    }
}

/// The slider: a thin line and a round knob.
struct Track: View {
    @Binding var value: Double
    let range: ClosedRange<Double>
    @Environment(\.isEnabled) var enabled
    @State var grab: CGFloat? = nil      // where on the knob it was taken: it does not jump then
    private let knob: CGFloat = 18
    init(value: Binding<Double>, range: ClosedRange<Double>) { _value = value; self.range = range }
    var body: some View {
        GeometryReader { g in
            let room = max(g.size.width - knob, 1)
            let x = room * place
            ZStack(alignment: .leading) {
                Capsule().fill(Look.groove).frame(height: 4)
                Capsule().fill(Look.blue).frame(width: x + knob / 2, height: 4)
                Circle().fill(Color(white: 0.85)).frame(width: knob, height: knob).shadow(color: Color.black.opacity(0.45), radius: 1.5, y: 1).offset(x: x)
            }
            .frame(width: g.size.width, height: g.size.height)
            .contentShape(Rectangle())
            .gesture(DragGesture(minimumDistance: 0).onChanged { v in
                if grab == nil { grab = abs(v.startLocation.x - x - knob / 2) <= knob / 2 ? v.startLocation.x - x : knob / 2 }
                move(to: v.location.x - (grab ?? knob / 2), room)
            }.onEnded { _ in grab = nil })
        }
        .frame(height: 24).opacity(enabled ? 1 : 0.4)
        .accessibilityRepresentation { Slider(value: $value, in: range) }
    }
    private var place: CGFloat {
        let all = range.upperBound - range.lowerBound
        guard all > 0 else { return 0 }
        return CGFloat((min(max(value, range.lowerBound), range.upperBound) - range.lowerBound) / all)
    }
    private func move(to x: CGFloat, _ room: CGFloat) {
        let part = Double(min(max(x, 0), room) / room)
        value = range.lowerBound + part * (range.upperBound - range.lowerBound)
    }
}

/// The number beside a slider, typed or stepped; a button held down goes on. Where a range ends at stock ("−120 ... 0"), "80" and "-80" mean the same.
/// What is typed counts as soon as it is inside the range, so Apply can be pressed without Return. 1.18.4: a click into the box takes the whole number, as a
/// click put the cursor behind it and "-30" typed there became "0-30", which was thrown away without a word; such a text now counts from its last sign on.
struct NumberBox: View {
    @Binding var value: Int
    let range: ClosedRange<Int>
    let step: Int
    let unit: String
    let move: ((Int) -> Int)?      // what a press on - (-1) or + (1) gives, where that is not one step more or less
    @State private var text: String
    @FocusState private var typing: Bool
    init(value: Binding<Int>, range: ClosedRange<Int>, step: Int, unit: String = "", move: ((Int) -> Int)? = nil) {
        _value = value; self.range = range; self.step = step; self.unit = unit; self.move = move
        _text = State(initialValue: Self.shown(value.wrappedValue, range))
    }
    var body: some View {
        HStack(spacing: 0) {
            TextField("", text: $text)
                .textFieldStyle(.plain).font(.system(size: 14, weight: .medium)).monospacedDigit().padding(.leading, 11).frame(width: unit.isEmpty ? 64 : 46)
                .focused($typing)
                .onSubmit { finish() }
                .onChange(of: typing) { _, now in if now { takeAll() } else { finish() } }
                .onChange(of: text) { _, now in if typing, let n = number(now), range.contains(n) { value = n } }
                .onChange(of: value) { _, now in if !typing || number(text) != now { text = Self.shown(now, range) } }
            if !unit.isEmpty { Text(unit).font(.system(size: 12)).foregroundStyle(.secondary).frame(width: 18, alignment: .leading) }
            press("minus", -1, value <= range.lowerBound)
            press("plus", 1, value >= range.upperBound)
        }
        .frame(height: 32)
        .background(RoundedRectangle(cornerRadius: 8).fill(Look.control))
    }
    private func press(_ symbol: String, _ way: Int, _ end: Bool) -> some View {
        HStack(spacing: 0) {
            Rectangle().fill(Color.white.opacity(0.10)).frame(width: 1)
            Button { value = inside(move?(way) ?? value + way * step) } label: {
                Image(systemName: symbol).font(.system(size: 12, weight: .bold)).frame(width: 33, height: 32).contentShape(Rectangle())
            }.buttonStyle(.plain).buttonRepeatBehavior(.enabled).disabled(end)
        }
    }
    private func inside(_ n: Int) -> Int { min(max(n, range.lowerBound), range.upperBound) }
    private func number(_ s: String) -> Int? {
        var t = s.filter { !$0.isWhitespace }
        for dash in ["−", "–", "—"] { t = t.replacingOccurrences(of: dash, with: "-") }
        if let i = t.lastIndex(where: { $0 == "-" || $0 == "+" }) { t = String(t[i...]) }
        guard let n = Int(t), (-99_999...99_999).contains(n) else { return nil }
        return range.upperBound == 0 ? -abs(n) : n
    }
    private func finish() {
        if let n = number(text) { value = inside(n) }
        text = Self.shown(value, range)
    }
    /// "+194" where a value can be on either side of stock: above and below must not look alike.
    private static func shown(_ n: Int, _ range: ClosedRange<Int>) -> String { n > 0 && range.lowerBound < 0 ? "+\(n)" : String(n) }
    /// Once the mouse button is up again, and not where a part of the number was marked with it.
    private func takeAll() {
        Task { @MainActor in
            for _ in 0..<60 {
                try? await Task.sleep(nanoseconds: 30_000_000)
                if NSEvent.pressedMouseButtons == 0 { break }
            }
            guard typing, let field = NSApp.keyWindow?.firstResponder as? NSTextView, field.selectedRange().length == 0 else { return }
            field.selectAll(nil)
        }
    }
}

/// One setting: name, slider, number.
struct SettingRow: View {
    let name: String
    var note = ""
    @Binding var value: Int
    let range: ClosedRange<Int>
    var step = 1
    var body: some View {
        HStack(spacing: 16) {
            RowName(name: name, note: note)
            if range.upperBound - range.lowerBound >= step {
                Track(value: Binding(get: { Double(value) }, set: { value = snapped($0) }), range: Double(range.lowerBound)...Double(range.upperBound))
                NumberBox(value: $value, range: range, step: step)
            } else {
                Text(T("not supported by this card or driver")).foregroundStyle(.secondary)
                Spacer(minLength: 0)
            }
        }.rowSpace()
    }
    /// To the next step counted from stock: 0, or the lower end of a range that starts above it (the VRAM clock).
    private func snapped(_ v: Double) -> Int {
        let from = range.lowerBound > 0 ? range.lowerBound : 0
        let n = from + Int(((v - Double(from)) / Double(step)).rounded()) * step
        return min(max(n, range.lowerBound), range.upperBound)
    }
}

/// 1.18.5: the power limit in per cent of the card's own limit and in watts, either can be typed. The driver takes whole per cent, so the watts go in the
/// steps these make (3 W on a 304 W card): what stands there is what the card gets.
struct PowerRow: View {
    let note: String
    @Binding var percent: Int
    let range: ClosedRange<Int>
    let board: Int      // the card's own limit in watts, 0 = not known
    var body: some View {
        HStack(spacing: 16) {
            RowName(name: T("Power limit"), note: note)
            if range.upperBound > range.lowerBound {
                Track(value: Binding(get: { Double(percent) }, set: { percent = inside(Int($0.rounded())) }), range: Double(range.lowerBound)...Double(range.upperBound))
                HStack(spacing: 8) {
                    NumberBox(value: $percent, range: range, step: 1, unit: "%")
                    if board > 0 {
                        NumberBox(value: Binding(get: { watts(percent) }, set: { percent = inside(near($0)) }), range: watts(range.lowerBound)...watts(range.upperBound), step: 1, unit: "W",
                                  move: { way in watts(inside(percent + way)) })
                    }
                }
            } else {
                Text(T("not supported by this card or driver")).foregroundStyle(.secondary)
                Spacer(minLength: 0)
            }
        }.rowSpace()
    }
    private func watts(_ p: Int) -> Int { board * p / 100 }
    /// The per cent whose watts come nearest: the first that gives as much, or the one below it.
    private func near(_ w: Int) -> Int {
        let up = (w * 100 + board - 1) / board
        return abs(watts(up - 1) - w) < abs(watts(up) - w) ? up - 1 : up
    }
    private func inside(_ p: Int) -> Int { min(max(p, range.lowerBound), range.upperBound) }
}

/// A choice between a few words; none is chosen when `on` is nil.
struct Segments: View {
    let names: [String]
    let on: Int?
    let pick: (Int) -> Void
    @Environment(\.isEnabled) var enabled
    init(_ names: [String], on: Int?, pick: @escaping (Int) -> Void) { self.names = names; self.on = on; self.pick = pick }
    var body: some View {
        HStack(spacing: 2) {
            ForEach(names.indices, id: \.self) { i in
                Button { pick(i) } label: {
                    Text(names[i]).font(.system(size: 13, weight: .semibold)).lineLimit(1).minimumScaleFactor(0.8)
                        .frame(maxWidth: .infinity).frame(height: 28).contentShape(Rectangle())
                }
                .buttonStyle(.plain)
                .background(RoundedRectangle(cornerRadius: 6).fill(on == i ? Look.chosen : Color.clear))
            }
        }
        .padding(2).background(RoundedRectangle(cornerRadius: 8).fill(Look.control)).opacity(enabled ? 1 : 0.5)
    }
}

/// The empty top of the window: it moves the window, and a double click makes the window as large as the screen or gives it its size back, at once.
struct TitleArea: NSViewRepresentable {
    func makeNSView(context: Context) -> NSView { TitleAreaView() }
    func updateNSView(_ view: NSView, context: Context) {}
}
final class TitleAreaView: NSView {
    private static let sizes = NSMapTable<NSWindow, NSValue>.weakToStrongObjects()      // the size before
    override var mouseDownCanMoveWindow: Bool { false }
    override func acceptsFirstMouse(for event: NSEvent?) -> Bool { true }
    override func mouseDown(with event: NSEvent) {
        guard let w = window else { return }
        if event.clickCount != 2 { w.performDrag(with: event); return }
        if UserDefaults.standard.string(forKey: "AppleActionOnDoubleClick") == "Minimize" { w.performMiniaturize(nil) } else { Self.grow(w) }      // chosen in System Settings
    }
    private static func grow(_ w: NSWindow) {
        guard !w.styleMask.contains(.fullScreen), let room = w.screen?.visibleFrame else { return }
        let now = w.frame
        let isFull = abs(now.minX - room.minX) < 8 && abs(now.minY - room.minY) < 8 && abs(now.width - room.width) < 8 && abs(now.height - room.height) < 8
        if isFull {
            let width = min(1160, room.width), height = min(900, room.height)
            let middle = NSRect(x: room.midX - width / 2, y: room.midY - height / 2, width: width, height: height)
            w.setFrame(sizes.object(forKey: w)?.rectValue ?? middle, display: true)
        } else {
            sizes.setObject(NSValue(rect: now), forKey: w)
            w.setFrame(room, display: true)
        }
    }
}
