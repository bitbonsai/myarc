import MyArcCoreFFI
import SwiftUI
import UIKit

public struct SpaceThemeDraft: Equatable, Sendable {
    public var color: UInt32
    public var opacity: Int
    public var useGradient: Bool
    public var color2: UInt32
    public var angle: Int
    public var grain: Int

    public init(
        color: UInt32 = 0x666789, opacity: Int = 80, useGradient: Bool = false,
        color2: UInt32 = 0x7C3AED, angle: Int = 45, grain: Int = 0
    ) {
        self.color = color & 0xFFFFFF
        self.opacity = min(100, max(0, opacity))
        self.useGradient = useGradient
        self.color2 = color2 & 0xFFFFFF
        self.angle = min(359, max(0, angle))
        self.grain = min(100, max(0, grain))
    }

    public init(space: SpaceDTO) {
        let theme = space.theme
        self.init(
            color: theme?.color ?? 0x666789,
            opacity: Int(theme?.opacity ?? 80),
            useGradient: space.themeColor2 != nil,
            color2: space.themeColor2 ?? 0x7C3AED,
            angle: Int(space.themeAngle ?? 45),
            grain: Int(space.themeGrain))
    }

    public var themeDTO: SpaceThemeDTO {
        SpaceThemeDTO(color: color, opacity: UInt8(clamping: opacity))
    }

    public var angleValue: UInt16 { UInt16(clamping: angle) }
    public var grainValue: UInt8 { UInt8(clamping: grain) }
    public var color2Value: UInt32? { useGradient ? color2 : nil }
}

public struct SpaceThemePickerView: View {
    @Environment(\.colorScheme) private var colorScheme
    @Binding private var draft: SpaceThemeDraft
    private let onPreview: ((SpaceThemeDraft) -> Void)?
    private let onReset: (() -> Void)?

    public init(
        draft: Binding<SpaceThemeDraft>,
        onPreview: ((SpaceThemeDraft) -> Void)? = nil,
        onReset: (() -> Void)? = nil
    ) {
        _draft = draft
        self.onPreview = onPreview
        self.onReset = onReset
    }

    private func update(_ change: (inout SpaceThemeDraft) -> Void) {
        var next = draft
        change(&next)
        draft = next
        onPreview?(next)
    }

    public var body: some View {
        let tint = SidebarTintEngine.tint(
            dark: colorScheme == .dark, theme: draft.themeDTO, color2: draft.color2Value,
            grain: draft.grain, angleDegrees: draft.angle)
        VStack(alignment: .leading, spacing: 14) {
            RoundedRectangle(cornerRadius: 10)
                .fill(Color.clear)
                .background(SpaceThemeBackgroundView(tint: tint))
                .frame(height: 56)
                .clipShape(RoundedRectangle(cornerRadius: 10))
                .accessibilityLabel("Theme preview")

            VStack(alignment: .leading, spacing: 8) {
                Text("Presets").font(.caption).foregroundStyle(.secondary)
                LazyVGrid(columns: Array(repeating: GridItem(.flexible()), count: 9), spacing: 8) {
                    ForEach(SidebarTintEngine.themePresets, id: \.self) { preset in
                        Button {
                            update { $0.color = preset }
                        } label: {
                            Circle()
                                .fill(Color(rgb24: preset))
                                .frame(width: 24, height: 24)
                                .overlay {
                                    if draft.color == preset {
                                        Circle().strokeBorder(MyArcColors.primary, lineWidth: 2)
                                    }
                                }
                        }
                        .buttonStyle(.plain)
                        .accessibilityLabel(String(format: "Preset %06X", preset))
                    }
                }
            }

            ColorPicker(
                "Color 1",
                selection: Binding(
                    get: { Color(rgb24: draft.color) },
                    set: { newColor in update { $0.color = newColor.rgb24 } }
                ),
                supportsOpacity: false)

            Toggle(
                "Gradient",
                isOn: Binding(
                    get: { draft.useGradient },
                    set: { value in update { $0.useGradient = value } }
                ))

            if draft.useGradient {
                ColorPicker(
                    "Color 2",
                    selection: Binding(
                        get: { Color(rgb24: draft.color2) },
                        set: { newColor in update { $0.color2 = newColor.rgb24 } }
                    ),
                    supportsOpacity: false)
            }

            VStack(alignment: .leading, spacing: 4) {
                Text("Angle: \(draft.angle)°").font(.caption)
                Slider(
                    value: Binding(
                        get: { Double(draft.angle) },
                        set: { value in update { $0.angle = Int(value.rounded()) % 360 } }
                    ), in: 0...359, step: 1)
            }
            .disabled(!draft.useGradient)
            .opacity(draft.useGradient ? 1 : 0.5)

            VStack(alignment: .leading, spacing: 4) {
                Text("Opacity: \(draft.opacity)%").font(.caption)
                Slider(
                    value: Binding(
                        get: { Double(draft.opacity) },
                        set: { value in update { $0.opacity = Int(value.rounded()) } }
                    ), in: 0...100, step: 1)
            }

            VStack(alignment: .leading, spacing: 4) {
                Text("Grain: \(draft.grain)%").font(.caption)
                Slider(
                    value: Binding(
                        get: { Double(draft.grain) },
                        set: { value in update { $0.grain = Int(value.rounded()) } }
                    ), in: 0...100, step: 1)
            }

            Button("Reset to Default (Dusk)", role: .destructive) {
                if let onReset {
                    onReset()
                } else {
                    let reset = SpaceThemeDraft()
                    draft = reset
                    onPreview?(reset)
                }
            }
            .buttonStyle(.borderless)
            .frame(maxWidth: .infinity, alignment: .leading)
        }
    }
}

private extension Color {
    var rgb24: UInt32 {
        var red: CGFloat = 0
        var green: CGFloat = 0
        var blue: CGFloat = 0
        var alpha: CGFloat = 0
        guard UIColor(self).getRed(&red, green: &green, blue: &blue, alpha: &alpha) else {
            return 0
        }
        func channel(_ value: CGFloat) -> UInt32 {
            UInt32(max(0, min(255, (value * 255).rounded())))
        }
        return (channel(red) << 16) | (channel(green) << 8) | channel(blue)
    }
}

struct SpaceThemeEditorSheet: View {
    @EnvironmentObject private var model: BrowserViewModel
    @Environment(\.dismiss) private var dismiss
    let spaceId: UInt64
    let profileID: UUID
    let spaceName: String
    @State private var draft: SpaceThemeDraft

    init(space: SpaceDTO, profileID: UUID) {
        self.spaceId = space.id
        self.profileID = profileID
        self.spaceName = space.name
        _draft = State(initialValue: SpaceThemeDraft(space: space))
    }

    var body: some View {
        NavigationStack {
            ScrollView {
                SpaceThemePickerView(
                    draft: $draft,
                    onPreview: { next in
                        _ = model.setSpaceTheme(
                            spaceId: spaceId, state: next, in: profileID)
                    },
                    onReset: {
                        _ = model.resetSpaceTheme(spaceId: spaceId, in: profileID)
                        draft = SpaceThemeDraft()
                    })
                    .padding()
            }
            .navigationTitle(spaceName)
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .confirmationAction) {
                    Button("Done") { dismiss() }
                }
            }
        }
    }
}
