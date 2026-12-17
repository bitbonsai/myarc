import MyArcCoreFFI
import SwiftUI

public enum SpaceIconCatalog {
    public static let defaultSymbol = "house.fill"

    private static let symbols: [String: String] = [
        "star": "star.fill",
        "heart": "heart.fill",
        "house": "house.fill",
        "briefcase": "briefcase.fill",
        "book-open": "book.fill",
        "graduation-cap": "graduationcap.fill",
        "code": "chevron.left.forwardslash.chevron.right",
        "terminal": "terminal.fill",
        "music": "music.note",
        "headphones": "headphones",
        "camera": "camera.fill",
        "film": "film.fill",
        "gamepad-2": "gamecontroller.fill",
        "palette": "paintpalette.fill",
        "pen-tool": "pencil.tip",
        "coffee": "cup.and.saucer.fill",
        "utensils": "fork.knife",
        "shopping-cart": "cart.fill",
        "plane": "airplane",
        "car": "car.fill",
        "globe": "globe",
        "map-pin": "mappin",
        "rocket": "paperplane.fill",  // No rocket SF Symbol; SpaceIconView draws Lucide `rocket`.
        "lightbulb": "lightbulb.fill",
        "flame": "flame.fill",
        "zap": "bolt.fill",
        "leaf": "leaf.fill",
        "sun": "sun.max.fill",
        "moon": "moon.fill",
        "cloud": "cloud.fill",
        "umbrella": "umbrella.fill",
        "gift": "gift.fill",
        "trophy": "trophy.fill",
        "dumbbell": "dumbbell.fill",
        "wallet": "wallet.pass.fill",
        "chart-column": "chart.bar.fill",
        "calendar": "calendar",
        "mail": "envelope.fill",
        "users": "person.2.fill",
        "flask-conical": "flask.fill",
        "wrench": "wrench.fill",
        "shield": "shield.fill",
        "folder": "folder.fill",
        "sparkles": "sparkles",
        "dog": "pawprint.fill",
        "bot": "cpu",
    ]

    public static func sfSymbol(for name: String) -> String {
        symbols[name] ?? defaultSymbol
    }

    /// Named icons drawn with Lucide glyphs instead of SF Symbols (no SF equivalent exists).
    public static func lucideGlyph(for name: String) -> LucideGlyph? {
        switch name {
        case "rocket": return .rocket
        default: return nil
        }
    }

    public static let pickerNamedIcons: [String] = [
        "star", "heart", "house", "briefcase", "book-open", "graduation-cap",
        "code", "terminal", "music", "headphones", "camera", "film",
        "gamepad-2", "palette", "pen-tool", "coffee", "utensils",
        "shopping-cart", "plane", "car", "globe", "map-pin", "rocket",
        "lightbulb", "flame", "zap", "leaf", "sun", "moon", "cloud",
        "umbrella", "gift", "trophy", "dumbbell", "wallet", "chart-column",
        "calendar", "mail", "users", "flask-conical", "wrench", "shield",
        "folder", "sparkles", "dog",
    ]

    public static let pickerEmojis: [String] = [
        "📖", "📝", "💡", "🎯", "🧭", "🎨", "🎵", "🎬", "🧪", "💼",
        "🏠", "🌍", "🚀", "🔥", "⭐", "❤️", "☕", "🍜", "✈️", "🎮",
        "📚", "🛒", "📊", "📅", "✉️", "👥", "🌱", "☀️", "🌙", "☁️",
        "🎁", "🏆", "🔧", "🐶", "🤖", "💻", "🧠", "🎧", "📷", "🗺️",
    ]
}

public struct SpaceIconView: View {
    public let icon: SpaceIconDTO?
    public let size: CGFloat

    public init(icon: SpaceIconDTO?, size: CGFloat = 18) {
        self.icon = icon
        self.size = size
    }

    public var body: some View {
        Group {
            if let icon {
                switch icon {
                case .emoji(let value):
                    Text(value).font(.system(size: size * 0.9))
                case .named(let name):
                    if let glyph = SpaceIconCatalog.lucideGlyph(for: name) {
                        LucideIcon(glyph, size: size)
                    } else {
                        Image(systemName: SpaceIconCatalog.sfSymbol(for: name))
                            .resizable()
                            .aspectRatio(contentMode: .fit)
                    }
                }
            } else {
                Image(systemName: SpaceIconCatalog.defaultSymbol)
                    .resizable()
                    .aspectRatio(contentMode: .fit)
            }
        }
        .frame(width: size, height: size)
    }
}
