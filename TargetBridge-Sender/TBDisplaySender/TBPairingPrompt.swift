import AppKit
import SwiftUI

/// Asks for the code a Receiver shows. One small window per session, which
/// leaves running sessions undisturbed (a modal dialog would stall them).
@MainActor
final class TBPairingPrompt: NSObject, NSWindowDelegate {
    static let shared = TBPairingPrompt()

    enum Notice {
        case none, wrongCode, expired
    }

    private struct Entry {
        let window: NSWindow
        let notice: Notice
        let onCode: (String) -> Void
        let onCancel: () -> Void
    }

    private var entries: [UUID: Entry] = [:]

    func isOpen(_ sessionID: UUID) -> Bool { entries[sessionID] != nil }

    func notice(for sessionID: UUID) -> Notice? { entries[sessionID]?.notice }

    func enter(_ code: String, for sessionID: UUID) {
        guard let entry = entries[sessionID] else { return }
        close(sessionID)
        entry.onCode(code)
    }

    func show(
        sessionID: UUID,
        receiver: String,
        notice: Notice,
        language: TBDisplaySenderLanguage,
        onCode: @escaping (String) -> Void,
        onCancel: @escaping () -> Void
    ) {
        close(sessionID)
        let view = TBPairingPromptView(
            receiver: receiver, notice: notice, language: language,
            onCode: { [weak self] in self?.enter($0, for: sessionID) },
            onCancel: { [weak self] in self?.entries[sessionID]?.window.performClose(nil) }
        )
        let window = NSWindow(contentViewController: NSHostingController(rootView: view))
        window.styleMask = [.titled, .closable]
        window.title = TBDisplaySenderL10n.text("sender.pairing.title", language)
        window.appearance = NSAppearance(named: .darkAqua)
        window.isReleasedWhenClosed = false
        window.level = .floating
        window.delegate = self
        window.center()
        entries[sessionID] = Entry(window: window, notice: notice, onCode: onCode, onCancel: onCancel)
        window.makeKeyAndOrderFront(nil)
        NSApp.activate(ignoringOtherApps: true)
    }

    /// Closes without counting as Cancel.
    func close(_ sessionID: UUID) {
        guard let entry = entries.removeValue(forKey: sessionID) else { return }
        entry.window.delegate = nil
        entry.window.close()
    }

    /// Cancel, Esc or the close button.
    func windowWillClose(_ notification: Notification) {
        guard let window = notification.object as? NSWindow,
              let (id, entry) = entries.first(where: { $0.value.window === window }) else { return }
        entries[id] = nil
        entry.onCancel()
    }
}

private struct TBPairingPromptView: View {
    let receiver: String
    let notice: TBPairingPrompt.Notice
    let language: TBDisplaySenderLanguage
    let onCode: (String) -> Void
    let onCancel: () -> Void

    @State private var typed = ""
    @FocusState private var focused: Bool

    private var code: String? { TBPairing.normalizedCode(typed) }

    var body: some View {
        VStack(alignment: .leading, spacing: 14) {
            Text(TBDisplaySenderL10n.text("sender.pairing.text", language, ["receiver": receiver]))
                .fixedSize(horizontal: false, vertical: true)
            switch notice {
            case .none:
                EmptyView()
            case .wrongCode:
                Text(TBDisplaySenderL10n.text("sender.pairing.wrong_code", language)).foregroundStyle(.orange)
            case .expired:
                Text(TBDisplaySenderL10n.text("sender.pairing.expired", language)).foregroundStyle(.orange)
            }
            TextField("••• •••", text: $typed)
                .font(.system(size: 28, weight: .medium).monospacedDigit())
                .multilineTextAlignment(.center)
                .textFieldStyle(.roundedBorder)
                .focused($focused)
                .onSubmit(submit)
            HStack {
                Spacer()
                Button(TBDisplaySenderL10n.text("sender.pairing.cancel", language), action: onCancel)
                    .keyboardShortcut(.cancelAction)
                Button(TBDisplaySenderL10n.text("sender.pairing.pair", language), action: submit)
                    .keyboardShortcut(.defaultAction)
                    .disabled(code == nil)
            }
        }
        .padding(20)
        .frame(width: 380)
        .onAppear { focused = true }
    }

    private func submit() {
        guard let code else { return }
        onCode(code)
    }
}
