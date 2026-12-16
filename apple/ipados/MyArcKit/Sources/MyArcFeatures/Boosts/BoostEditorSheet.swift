import MyArcCoreFFI
import MyArcStorage
import SwiftUI
import UIKit

struct BoostEditorSheet: View {
    let session: ProfileSession
    let onChange: () -> Void
    let onDeleted: (() -> Void)?

    @Environment(\.dismiss) private var dismiss

    @State private var boost: BoostDTO
    @State private var name: String
    @State private var colorMode: ColorModeDTO
    @State private var palette: BoostPaletteDTO
    @State private var font: FontPresetDTO
    @State private var textScale: Double
    @State private var hiddenSelectors: [String]
    @State private var newSelector = ""
    @State private var selectorError: String?
    @State private var customCss: String
    @State private var cssFindings: [CSSFindingDTO] = []
    @State private var cssError: String?
    @State private var errorMessage: String?

    private static let defaultPalette = BoostPaletteDTO(
        background: 0xFFFFFF, text: 0x182432, accent: 0x034BF4,
        contrast: 50, brightness: 50, saturation: 50, tintStrength: 50)

    private static let fontPresets: [(FontPresetDTO, String)] = [
        (.default, "Default"), (.systemSans, "Sans"), (.systemSerif, "Serif"),
        (.systemMono, "Mono"), (.rounded, "Rounded"), (.geometric, "Geometric"),
        (.humanist, "Humanist"), (.grotesk, "Grotesk"), (.didone, "Didone"),
        (.slabSerif, "Slab"), (.classicSerif, "Classic"), (.typewriter, "Typewriter"),
        (.handwritten, "Hand"), (.condensed, "Condensed"), (.wide, "Wide"),
        (.comic, "Comic"),
    ]

    init(
        session: ProfileSession,
        boost: BoostDTO,
        onChange: @escaping () -> Void,
        onDeleted: (() -> Void)? = nil
    ) {
        self.session = session
        self.onChange = onChange
        self.onDeleted = onDeleted
        let appearance = boost.appearance
        _boost = State(initialValue: boost)
        _name = State(initialValue: boost.name)
        _colorMode = State(initialValue: appearance.colorMode ?? .none)
        _palette = State(initialValue: appearance.palette ?? Self.defaultPalette)
        _font = State(initialValue: appearance.font ?? .default)
        _textScale = State(initialValue: Double(appearance.textScalePct ?? 100))
        _hiddenSelectors = State(initialValue: boost.hiddenSelectors)
        _customCss = State(initialValue: boost.customCss)
    }

    var body: some View {
        NavigationStack {
            ScrollView {
                VStack(alignment: .leading, spacing: 18) {
                    header
                    if let errorMessage {
                        Text(errorMessage)
                            .font(.caption)
                            .foregroundStyle(MyArcColors.danger)
                    }
                    colorSection
                    typographySection
                    hiddenSection
                    customCssSection
                }
                .padding(16)
            }
            .navigationTitle("Edit Boost")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .confirmationAction) {
                    Button("Done") { dismiss() }
                }
            }
        }
        .presentationDetents([.medium, .large])
        .presentationCornerRadius(MyArcRadii.sheet)
    }

    private var header: some View {
        VStack(alignment: .leading, spacing: 10) {
            HStack(spacing: 10) {
                TextField("Boost name", text: $name)
                    .textFieldStyle(.roundedBorder)
                    .onChange(of: name) { _, value in commitName(value) }
                Toggle("Enabled", isOn: Binding(
                    get: { boost.enabled },
                    set: { setEnabled($0) }
                ))
                .labelsHidden()
                Button(role: .destructive) {
                    deleteBoost()
                } label: {
                    Image(systemName: "trash")
                }
                .accessibilityLabel("Delete Boost")
            }
            HStack(spacing: 6) {
                Image(systemName: "globe")
                    .font(.caption)
                Text(boost.origins.joined(separator: ", "))
                    .font(.caption.monospaced())
                    .lineLimit(2)
            }
            .padding(.horizontal, 8)
            .padding(.vertical, 4)
            .background(MyArcColors.primary.opacity(0.10), in: Capsule())
            .foregroundStyle(MyArcColors.primary)
        }
    }

    private var colorSection: some View {
        VStack(alignment: .leading, spacing: 10) {
            Text("Color Mode").font(.headline)
            HStack(spacing: 8) {
                modeButton(.none, icon: "circle.slash", label: "None")
                modeButton(.invert, icon: "lightbulb", label: "Invert")
                modeButton(.palette, icon: "slider.horizontal.3", label: "Palette")
            }
            if colorMode == .palette {
                VStack(spacing: 8) {
                    ColorPicker("Background", selection: colorBinding(.background), supportsOpacity: false)
                    ColorPicker("Text", selection: colorBinding(.text), supportsOpacity: false)
                    ColorPicker("Accent", selection: colorBinding(.accent), supportsOpacity: false)
                    paletteSlider("Contrast", value: palette.contrast, field: .contrast)
                    paletteSlider("Brightness", value: palette.brightness, field: .brightness)
                    paletteSlider("Saturation", value: palette.saturation, field: .saturation)
                    paletteSlider("Tint Strength", value: palette.tintStrength, field: .tint)
                }
                .padding(12)
                .background(Color.primary.opacity(0.04), in: RoundedRectangle(cornerRadius: MyArcRadii.sheet))
            }
        }
    }

    private func modeButton(_ mode: ColorModeDTO, icon: String, label: String) -> some View {
        Button {
            colorMode = mode
            if mode == .palette && boost.appearance.palette == nil {
                palette = Self.defaultPalette
            }
            updateAppearance()
        } label: {
            Label(label, systemImage: icon)
                .font(.caption.weight(.semibold))
                .frame(maxWidth: .infinity, minHeight: 34)
                .background(
                    colorMode == mode ? MyArcColors.primary.opacity(0.16) : Color.primary.opacity(0.06),
                    in: RoundedRectangle(cornerRadius: MyArcRadii.sidebarRow)
                )
                .foregroundStyle(colorMode == mode ? MyArcColors.primary : Color.primary)
        }
        .buttonStyle(.plain)
    }

    private var typographySection: some View {
        VStack(alignment: .leading, spacing: 10) {
            Text("Typography").font(.headline)
            LazyVGrid(
                columns: Array(repeating: GridItem(.flexible(), spacing: 6), count: 4),
                spacing: 6
            ) {
                ForEach(Self.fontPresets.indices, id: \.self) { index in
                    let preset = Self.fontPresets[index].0
                    let label = Self.fontPresets[index].1
                    Button {
                        font = preset
                        updateAppearance()
                    } label: {
                        Text(label)
                            .font(.caption)
                            .lineLimit(1)
                            .frame(maxWidth: .infinity, minHeight: 32)
                            .background(
                                font == preset
                                    ? MyArcColors.primary.opacity(0.16) : Color.primary.opacity(0.06),
                                in: RoundedRectangle(cornerRadius: MyArcRadii.sidebarRow)
                            )
                            .foregroundStyle(font == preset ? MyArcColors.primary : Color.primary)
                    }
                    .buttonStyle(.plain)
                }
            }
            HStack {
                Text("Text Scale").font(.subheadline)
                Spacer()
                Text("\(Int(textScale.rounded()))%").font(.caption.monospacedDigit())
            }
            Slider(value: $textScale, in: 50...200, step: 5) { editing in
                if !editing { updateAppearance() }
            }
            .onChange(of: textScale) { _, _ in updateAppearance() }
        }
    }

    private var hiddenSection: some View {
        VStack(alignment: .leading, spacing: 10) {
            Text("Hidden Elements").font(.headline)
            if hiddenSelectors.isEmpty {
                Text("No elements hidden yet.")
                    .font(.caption)
                    .foregroundStyle(.secondary)
            }
            ForEach(hiddenSelectors, id: \.self) { selector in
                HStack {
                    Text(selector)
                        .font(.caption.monospaced())
                        .lineLimit(1)
                    Spacer()
                    Button(role: .destructive) {
                        removeSelector(selector)
                    } label: {
                        Image(systemName: "trash")
                    }
                    .accessibilityLabel("Remove \(selector)")
                }
                .padding(.horizontal, 8)
                .padding(.vertical, 6)
                .background(Color.primary.opacity(0.05), in: RoundedRectangle(cornerRadius: MyArcRadii.sidebarRow))
            }
            HStack(spacing: 8) {
                TextField("CSS selector, e.g. .banner", text: $newSelector)
                    .font(.caption.monospaced())
                    .textInputAutocapitalization(.never)
                    .autocorrectionDisabled()
                    .textFieldStyle(.roundedBorder)
                    .onSubmit { addSelector() }
                Button("Add") { addSelector() }
                    .disabled(newSelector.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty)
            }
            if let selectorError {
                Text(selectorError)
                    .font(.caption)
                    .foregroundStyle(MyArcColors.danger)
            }
        }
    }

    private var customCssSection: some View {
        VStack(alignment: .leading, spacing: 10) {
            Text("Custom CSS").font(.headline)
            TextEditor(text: $customCss)
                .font(.system(.footnote, design: .monospaced))
                .textInputAutocapitalization(.never)
                .autocorrectionDisabled()
                .frame(minHeight: 120)
                .overlay(
                    RoundedRectangle(cornerRadius: MyArcRadii.sidebarRow)
                        .stroke(Color.primary.opacity(0.12))
                )
                .onChange(of: customCss) { _, value in commitCss(value) }
            if let cssError {
                Text(cssError)
                    .font(.caption)
                    .foregroundStyle(MyArcColors.danger)
            }
            if !cssFindings.isEmpty {
                VStack(alignment: .leading, spacing: 4) {
                    ForEach(cssFindings.indices, id: \.self) { index in
                        let finding = cssFindings[index]
                        Text("Line \(finding.line): \(finding.message)")
                            .font(.caption)
                            .foregroundStyle(MyArcColors.danger)
                    }
                }
            }
        }
    }

    private enum PaletteField {
        case background, text, accent, contrast, brightness, saturation, tint
    }

    private func paletteSlider(_ label: String, value: UInt8, field: PaletteField) -> some View {
        let doubleBinding = Binding<Double>(
            get: { Double(value) },
            set: { newValue in
                let clamped = UInt8(clamping: Int(newValue.rounded()))
                switch field {
                case .background, .text, .accent:
                    break
                case .contrast:
                    palette = BoostPaletteDTO(
                        background: palette.background, text: palette.text,
                        accent: palette.accent, contrast: clamped,
                        brightness: palette.brightness, saturation: palette.saturation,
                        tintStrength: palette.tintStrength)
                case .brightness:
                    palette = BoostPaletteDTO(
                        background: palette.background, text: palette.text,
                        accent: palette.accent, contrast: palette.contrast,
                        brightness: clamped, saturation: palette.saturation,
                        tintStrength: palette.tintStrength)
                case .saturation:
                    palette = BoostPaletteDTO(
                        background: palette.background, text: palette.text,
                        accent: palette.accent, contrast: palette.contrast,
                        brightness: palette.brightness, saturation: clamped,
                        tintStrength: palette.tintStrength)
                case .tint:
                    palette = BoostPaletteDTO(
                        background: palette.background, text: palette.text,
                        accent: palette.accent, contrast: palette.contrast,
                        brightness: palette.brightness, saturation: palette.saturation,
                        tintStrength: clamped)
                }
                updateAppearance()
            }
        )
        return HStack {
            Text(label).font(.caption)
            Slider(value: doubleBinding, in: 0...100, step: 1)
            Text("\(value)").font(.caption.monospacedDigit()).frame(width: 26)
        }
    }

    private func colorBinding(_ field: PaletteField) -> Binding<Color> {
        let current: UInt32
        switch field {
        case .background: current = palette.background
        case .text: current = palette.text
        case .accent: current = palette.accent
        default: current = 0
        }
        return Binding<Color>(
            get: { Color(rgb24: current & 0xFFFFFF) },
            set: { newColor in
                let rgb = Self.rgbValue(newColor)
                switch field {
                case .background:
                    palette = BoostPaletteDTO(
                        background: rgb, text: palette.text, accent: palette.accent,
                        contrast: palette.contrast, brightness: palette.brightness,
                        saturation: palette.saturation, tintStrength: palette.tintStrength)
                case .text:
                    palette = BoostPaletteDTO(
                        background: palette.background, text: rgb, accent: palette.accent,
                        contrast: palette.contrast, brightness: palette.brightness,
                        saturation: palette.saturation, tintStrength: palette.tintStrength)
                case .accent:
                    palette = BoostPaletteDTO(
                        background: palette.background, text: palette.text, accent: rgb,
                        contrast: palette.contrast, brightness: palette.brightness,
                        saturation: palette.saturation, tintStrength: palette.tintStrength)
                default:
                    break
                }
                updateAppearance()
            }
        )
    }

    private static func rgbValue(_ color: Color) -> UInt32 {
        let uiColor = UIColor(color)
        var red: CGFloat = 0
        var green: CGFloat = 0
        var blue: CGFloat = 0
        var alpha: CGFloat = 0
        if uiColor.getRed(&red, green: &green, blue: &blue, alpha: &alpha) {
            let r = UInt32((min(1.0, max(0.0, red)) * 255).rounded())
            let g = UInt32((min(1.0, max(0.0, green)) * 255).rounded())
            let b = UInt32((min(1.0, max(0.0, blue)) * 255).rounded())
            return (r << 16) | (g << 8) | b
        }
        var white: CGFloat = 0
        if uiColor.getWhite(&white, alpha: &alpha) {
            let value = UInt32((min(1.0, max(0.0, white)) * 255).rounded())
            return (value << 16) | (value << 8) | value
        }
        return 0
    }

    private func appearance() -> BoostAppearanceDTO {
        BoostAppearanceDTO(
            colorMode: colorMode,
            palette: colorMode == .palette ? palette : nil,
            font: font,
            textScalePct: UInt16(clamping: Int(textScale.rounded())),
            textTransform: boost.appearance.textTransform ?? TextTransformDTO.none
        )
    }

    private func commitName(_ value: String) {
        let trimmed = value.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty, trimmed != boost.name else { return }
        do {
            let updated = try session.boosts.update(boostId: boost.id, name: trimmed)
            boost = updated.boost
            if name != boost.name { name = boost.name }
            errorMessage = nil
            try persist()
        } catch {
            errorMessage = error.localizedDescription
        }
    }

    private func setEnabled(_ enabled: Bool) {
        do {
            _ = try session.boosts.setEnabled(boostId: boost.id, enabled: enabled)
            if let updated = try? session.boosts.list().boosts.first(where: { $0.id == boost.id }) {
                boost = updated
            }
            errorMessage = nil
            try persist()
        } catch {
            errorMessage = error.localizedDescription
        }
    }

    private func updateAppearance() {
        do {
            let updated = try session.boosts.update(boostId: boost.id, appearance: appearance())
            boost = updated.boost
            errorMessage = nil
            try persist()
        } catch {
            errorMessage = error.localizedDescription
        }
    }

    private func addSelector() {
        let candidate = newSelector.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !candidate.isEmpty else { return }
        do {
            let updated = try session.boosts.update(
                boostId: boost.id, hiddenSelectors: hiddenSelectors + [candidate])
            boost = updated.boost
            hiddenSelectors = updated.boost.hiddenSelectors
            newSelector = ""
            selectorError = nil
            errorMessage = nil
            try persist()
        } catch {
            selectorError = error.localizedDescription
        }
    }

    private func removeSelector(_ selector: String) {
        do {
            let updated = try session.boosts.update(
                boostId: boost.id,
                hiddenSelectors: hiddenSelectors.filter { $0 != selector })
            boost = updated.boost
            hiddenSelectors = updated.boost.hiddenSelectors
            selectorError = nil
            errorMessage = nil
            try persist()
        } catch {
            selectorError = error.localizedDescription
        }
    }

    private func commitCss(_ value: String) {
        do {
            let result = try session.boosts.sanitizeCss(css: value)
            cssFindings = result.findings
            if !result.findings.isEmpty {
                cssError = nil
                return
            }
            cssError = nil
            guard value != boost.customCss else { return }
            let updated = try session.boosts.update(boostId: boost.id, customCss: value)
            boost = updated.boost
            errorMessage = nil
            try persist()
        } catch {
            cssError = error.localizedDescription
        }
    }

    private func deleteBoost() {
        do {
            try session.boosts.delete(boostId: boost.id)
            try session.persistBoosts()
            onDeleted?()
            onChange()
            dismiss()
        } catch {
            errorMessage = error.localizedDescription
        }
    }

    private func persist() throws {
        try session.persistBoosts()
        onChange()
    }
}
