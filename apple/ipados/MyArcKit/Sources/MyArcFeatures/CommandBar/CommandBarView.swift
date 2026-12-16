import MyArcCoreFFI
import SwiftUI
import UIKit

public struct CommandBarView: View {
    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    private let browser: BrowserViewModel
    @StateObject private var state: CommandBarModel
    @State private var isFocused = false

    public init(browser: BrowserViewModel, mode: CommandBarMode, initialQuery: String) {
        self.browser = browser
        _state = StateObject(
            wrappedValue: CommandBarModel(mode: mode, query: initialQuery, browser: browser))
    }

    public var body: some View {
        GeometryReader { geometry in
            let width = min(620, max(280, geometry.size.width - 48))
            ZStack(alignment: .top) {
                Color.black.opacity(0.12)
                    .ignoresSafeArea()
                    .onTapGesture { close() }

                VStack(spacing: 0) {
                    searchField
                    if !state.results.isEmpty {
                        Divider().opacity(0.5)
                        resultsList
                    }
                    if let hint = state.hintedText, !state.results.isEmpty {
                        Divider().opacity(0.5)
                        Text(hint)
                            .font(.caption)
                            .foregroundStyle(.secondary)
                            .frame(maxWidth: .infinity, alignment: .leading)
                            .padding(.horizontal, 14)
                            .frame(height: 34)
                    } else if state.results.isEmpty {
                        Text(state.hintedText ?? "No results")
                            .font(.subheadline)
                            .foregroundStyle(.secondary)
                            .frame(maxWidth: .infinity, alignment: .leading)
                            .padding(.horizontal, 14)
                            .frame(height: 44)
                    }
                }
                .frame(width: width)
                .background(
                    .regularMaterial,
                    in: RoundedRectangle(cornerRadius: MyArcRadii.sheet, style: .continuous)
                )
                .overlay(
                    RoundedRectangle(cornerRadius: MyArcRadii.sheet, style: .continuous)
                        .strokeBorder(.primary.opacity(0.12), lineWidth: 0.5)
                )
                .shadow(color: .black.opacity(0.22), radius: 24, x: 0, y: 12)
                .padding(.top, max(20, geometry.size.height * 0.12))
            }
            .frame(maxWidth: .infinity, maxHeight: .infinity)
        }
        .onAppear {
            DispatchQueue.main.async { isFocused = true }
        }
    }

    private var searchField: some View {
        HStack(spacing: 10) {
            Image(systemName: state.mode == .editCurrentURL ? "globe" : "magnifyingglass")
                .font(.system(size: 16, weight: .medium))
                .foregroundStyle(.secondary)
                .frame(width: 20)
            CommandBarTextField(
                text: $state.query,
                isFocused: $isFocused,
                placeholder: state.mode == .editCurrentURL
                    ? "Enter URL or search" : "Search or Enter URL",
                selectAllOnFocus: state.mode == .editCurrentURL,
                onSubmit: { state.executeHighlighted() },
                onMoveHighlight: { state.moveHighlight(by: $0) },
                onEscape: { close() }
            )
            .frame(maxWidth: .infinity)
            if !state.query.isEmpty {
                Button {
                    state.query = ""
                    isFocused = true
                } label: {
                    Image(systemName: "xmark.circle.fill")
                        .foregroundStyle(.secondary)
                }
                .buttonStyle(.plain)
                .accessibilityLabel("Clear")
            }
        }
        .padding(.horizontal, 14)
        .frame(height: 52)
    }

    private var resultsList: some View {
        ScrollViewReader { proxy in
            ScrollView {
                LazyVStack(spacing: 0) {
                    ForEach(Array(state.results.enumerated()), id: \.element.id) { index, item in
                        resultRow(item, index: index)
                            .id(item.id)
                    }
                }
                .padding(6)
            }
            .frame(maxHeight: 7 * 44 + 12)
            .onChange(of: state.highlightedIndex) { _, index in
                guard state.results.indices.contains(index) else { return }
                withAnimation(reduceMotion ? nil : .easeOut(duration: 0.12)) {
                    proxy.scrollTo(state.results[index].id, anchor: .center)
                }
            }
        }
    }

    private func resultRow(_ item: CommandBarResultItem, index: Int) -> some View {
        let highlighted = index == state.highlightedIndex
        return Button {
            state.execute(item)
        } label: {
            HStack(spacing: 10) {
                Image(systemName: item.symbolName)
                    .font(.system(size: 14, weight: .medium))
                    .foregroundStyle(highlighted ? MyArcColors.primary : .secondary)
                    .frame(width: 22)
                VStack(alignment: .leading, spacing: 1) {
                    Text(item.title)
                        .font(.callout)
                        .lineLimit(1)
                        .truncationMode(.tail)
                    if !item.subtitle.isEmpty {
                        Text(item.subtitle)
                            .font(.caption)
                            .foregroundStyle(.secondary)
                            .lineLimit(1)
                            .truncationMode(.middle)
                    }
                }
                Spacer(minLength: 4)
                if let shortcut = item.shortcut {
                    Text(shortcut)
                        .font(.caption2.monospaced())
                        .foregroundStyle(.secondary)
                        .padding(.horizontal, 6)
                        .padding(.vertical, 3)
                        .background(.primary.opacity(0.08), in: RoundedRectangle(cornerRadius: 6))
                }
            }
            .padding(.horizontal, 10)
            .frame(height: 44)
            .frame(maxWidth: .infinity, alignment: .leading)
            .background(
                RoundedRectangle(cornerRadius: MyArcRadii.sidebarRow)
                    .fill(highlighted ? MyArcColors.primary.opacity(0.16) : Color.clear)
            )
            .contentShape(Rectangle())
        }
        .buttonStyle(.plain)
        .onHover { hovering in
            if hovering { state.setHighlighted(index) }
        }
    }

    private func close() {
        isFocused = false
        browser.closeCommandBar()
    }
}

private struct CommandBarTextField: UIViewRepresentable {
    @Binding var text: String
    @Binding var isFocused: Bool
    let placeholder: String
    let selectAllOnFocus: Bool
    let onSubmit: () -> Void
    let onMoveHighlight: (Int) -> Void
    let onEscape: () -> Void

    func makeCoordinator() -> Coordinator {
        Coordinator(self)
    }

    func makeUIView(context: Context) -> CommandBarTextFieldControl {
        let field = CommandBarTextFieldControl()
        field.delegate = context.coordinator
        field.addTarget(
            context.coordinator, action: #selector(Coordinator.textChanged(_:)),
            for: .editingChanged)
        field.borderStyle = .none
        field.backgroundColor = .clear
        field.textColor = .label
        field.font = .systemFont(ofSize: 17)
        field.autocapitalizationType = .none
        field.autocorrectionType = .no
        field.spellCheckingType = .no
        field.returnKeyType = .go
        field.clearButtonMode = .never
        field.setContentHuggingPriority(.defaultLow, for: .horizontal)
        field.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
        field.accessibilityLabel = placeholder
        field.accessibilityIdentifier = "myarc.commandBar.input"
        field.placeholder = placeholder
        field.onMoveHighlight = { [weak coordinator = context.coordinator] delta in
            coordinator?.parent.onMoveHighlight(delta)
        }
        field.onEscape = { [weak coordinator = context.coordinator] in
            coordinator?.parent.onEscape()
        }
        return field
    }

    func updateUIView(_ field: CommandBarTextFieldControl, context: Context) {
        context.coordinator.parent = self
        if field.text != text { field.text = text }
        if field.placeholder != placeholder { field.placeholder = placeholder }
        field.accessibilityLabel = placeholder
        if isFocused {
            if !field.isFirstResponder {
                DispatchQueue.main.async { [weak field] in
                    guard let field, !field.isFirstResponder else { return }
                    field.becomeFirstResponder()
                }
            }
        } else if field.isFirstResponder {
            field.resignFirstResponder()
        }
    }

    final class Coordinator: NSObject, UITextFieldDelegate {
        var parent: CommandBarTextField
        private var didSelectAll = false

        init(_ parent: CommandBarTextField) {
            self.parent = parent
        }

        @objc func textChanged(_ field: UITextField) {
            let next = field.text ?? ""
            if parent.text != next { parent.text = next }
        }

        func textFieldDidBeginEditing(_ textField: UITextField) {
            if !parent.isFocused { parent.isFocused = true }
            guard parent.selectAllOnFocus, !didSelectAll else { return }
            didSelectAll = true
            DispatchQueue.main.async { [weak textField] in
                guard let textField, textField.isFirstResponder else { return }
                textField.selectedTextRange = textField.textRange(
                    from: textField.beginningOfDocument, to: textField.endOfDocument)
            }
        }

        func textFieldDidEndEditing(_ textField: UITextField) {
            if parent.isFocused { parent.isFocused = false }
        }

        func textFieldShouldReturn(_ textField: UITextField) -> Bool {
            parent.onSubmit()
            return false
        }
    }
}

final class CommandBarTextFieldControl: UITextField {
    var onMoveHighlight: ((Int) -> Void)?
    var onEscape: (() -> Void)?

    override var keyCommands: [UIKeyCommand]? {
        let up = UIKeyCommand(
            title: "Previous Result", image: nil, action: #selector(upArrowPressed),
            input: UIKeyCommand.inputUpArrow, modifierFlags: [])
        let down = UIKeyCommand(
            title: "Next Result", image: nil, action: #selector(downArrowPressed),
            input: UIKeyCommand.inputDownArrow, modifierFlags: [])
        let escape = UIKeyCommand(
            title: "Dismiss", image: nil, action: #selector(escapePressed),
            input: UIKeyCommand.inputEscape, modifierFlags: [])
        for command in [up, down, escape] {
            command.wantsPriorityOverSystemBehavior = true
        }
        return [up, down, escape]
    }

    @objc private func upArrowPressed() {
        onMoveHighlight?(-1)
    }

    @objc private func downArrowPressed() {
        onMoveHighlight?(1)
    }

    @objc private func escapePressed() {
        onEscape?()
    }
}
