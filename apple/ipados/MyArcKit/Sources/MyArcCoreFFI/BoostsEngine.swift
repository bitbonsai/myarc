import Foundation
import MyArcCoreC

public enum ColorModeDTO: String, Codable, Equatable, Sendable {
    case none, invert, palette
}

public enum TextTransformDTO: String, Codable, Equatable, Sendable {
    case none, uppercase, lowercase, capitalize
}

public enum FontPresetDTO: String, Codable, Equatable, Sendable {
    case `default`
    case systemSans = "system_sans"
    case systemSerif = "system_serif"
    case systemMono = "system_mono"
    case rounded, geometric, humanist, grotesk, didone
    case slabSerif = "slab_serif"
    case classicSerif = "classic_serif"
    case typewriter, handwritten, condensed, wide, comic
}

public struct BoostPaletteDTO: Codable, Equatable, Sendable {
    public let background: UInt32
    public let text: UInt32
    public let accent: UInt32
    public let contrast: UInt8
    public let brightness: UInt8
    public let saturation: UInt8
    public let tintStrength: UInt8

    public init(
        background: UInt32, text: UInt32, accent: UInt32, contrast: UInt8, brightness: UInt8,
        saturation: UInt8, tintStrength: UInt8
    ) {
        self.background = background
        self.text = text
        self.accent = accent
        self.contrast = contrast
        self.brightness = brightness
        self.saturation = saturation
        self.tintStrength = tintStrength
    }
}

public struct BoostAppearanceDTO: Codable, Equatable, Sendable {
    public let colorMode: ColorModeDTO?
    public let palette: BoostPaletteDTO?
    public let font: FontPresetDTO?
    public let textScalePct: UInt16?
    public let textTransform: TextTransformDTO?

    public init(
        colorMode: ColorModeDTO? = nil, palette: BoostPaletteDTO? = nil, font: FontPresetDTO? = nil,
        textScalePct: UInt16? = nil, textTransform: TextTransformDTO? = nil
    ) {
        self.colorMode = colorMode
        self.palette = palette
        self.font = font
        self.textScalePct = textScalePct
        self.textTransform = textTransform
    }
}

public struct CSSFindingDTO: Codable, Equatable, Sendable {
    public let line: Int
    public let reason: String
    public let message: String
}

public struct SanitizedCSSDTO: Codable, Equatable, Sendable {
    public let sanitized: String
    public let findings: [CSSFindingDTO]
}

public struct BoostListDTO: Codable, Equatable, Sendable {
    public let globalEnabled: Bool
    public let boosts: [BoostDTO]
}

public struct BoostUpdateDTO: Codable, Equatable, Sendable {
    public let changed: Bool
    public let boost: BoostDTO
}

public struct BoostRevisionDTO: Codable, Equatable, Sendable {
    public let version: UInt64
    public let updatedSecs: UInt64
    public let appearance: BoostAppearanceDTO
    public let hiddenSelectors: [String]
    public let customCss: String
}

public struct BoostDTO: Codable, Equatable, Sendable, Identifiable {
    public let id: UInt64
    public let name: String
    public let origins: [String]
    public let includeSubdomains: Bool
    public let applyToSubframes: Bool
    public let enabled: Bool
    public let version: UInt64
    public let updatedSecs: UInt64
    public let appearance: BoostAppearanceDTO
    public let hiddenSelectors: [String]
    public let customCss: String
    public let scriptPayload: String?
    public let revisions: [BoostRevisionDTO]
}

// Rust serializes access with a mutex. This instance owns the handle until deinit.
public final class BoostsEngine: @unchecked Sendable {
    private let handle: OpaquePointer

    public init() throws {
        handle = try makeHandle { _ in myarc_boosts_new() }
    }

    public init(json: String) throws {
        handle = try makeHandle { try myarc_boosts_from_json(checked(json), $0) }
    }

    deinit { myarc_boosts_free(handle) }

    public func encodeJSON() throws -> String {
        try consume(myarc_boosts_encode_json(handle))
    }

    private func dispatch<T: Decodable>(_ command: some Encodable, as: T.Type = T.self) throws -> T {
        try decode(myarc_boosts_dispatch(handle, encode(command)))
    }

    public func list() throws -> BoostListDTO {
        struct Request: Encodable {
            let op = "list"
        }
        return try dispatch(Request())
    }

    public func listForOrigin(origin: String, isSubframe: Bool = false) throws -> BoostListDTO {
        struct Request: Encodable {
            let op = "listForOrigin"
            let origin: String
            let isSubframe: Bool
        }
        return try dispatch(Request(origin: origin, isSubframe: isSubframe))
    }

    @discardableResult
    public func create(name: String, origins: [String], nowSecs: UInt64? = nil) throws -> UInt64 {
        struct Request: Encodable {
            let op = "create"
            let name: String
            let origins: [String]
            let nowSecs: UInt64?
        }
        struct Reply: Decodable { let boostId: UInt64 }
        return try dispatch(Request(name: name, origins: origins, nowSecs: nowSecs), as: Reply.self).boostId
    }

    @discardableResult
    public func update(
        boostId: UInt64, nowSecs: UInt64? = nil, name: String? = nil, origins: [String]? = nil,
        includeSubdomains: Bool? = nil, applyToSubframes: Bool? = nil, appearance: BoostAppearanceDTO? = nil,
        hiddenSelectors: [String]? = nil, customCss: String? = nil
    ) throws -> BoostUpdateDTO {
        struct Request: Encodable {
            let op = "update"
            let boostId: UInt64
            let nowSecs: UInt64?
            let name: String?
            let origins: [String]?
            let includeSubdomains: Bool?
            let applyToSubframes: Bool?
            let appearance: BoostAppearanceDTO?
            let hiddenSelectors: [String]?
            let customCss: String?
        }
        return try dispatch(
            Request(
                boostId: boostId, nowSecs: nowSecs, name: name, origins: origins,
                includeSubdomains: includeSubdomains, applyToSubframes: applyToSubframes,
                appearance: appearance, hiddenSelectors: hiddenSelectors, customCss: customCss))
    }

    @discardableResult
    public func setEnabled(boostId: UInt64, enabled: Bool, nowSecs: UInt64? = nil) throws -> Bool {
        struct Request: Encodable {
            let op = "setEnabled"
            let boostId: UInt64
            let enabled: Bool
            let nowSecs: UInt64?
        }
        return try dispatch(Request(boostId: boostId, enabled: enabled, nowSecs: nowSecs), as: Changed.self)
            .changed
    }

    @discardableResult
    public func setGlobalEnabled(enabled: Bool) throws -> Bool {
        struct Request: Encodable {
            let op = "setGlobalEnabled"
            let enabled: Bool
        }
        return try dispatch(Request(enabled: enabled), as: Changed.self).changed
    }

    public func delete(boostId: UInt64) throws {
        struct Request: Encodable {
            let op = "delete"
            let boostId: UInt64
        }
        _ = try dispatch(Request(boostId: boostId), as: Done.self)
    }

    public func compileForOrigin(origin: String, isSubframe: Bool = false) throws -> String {
        struct Request: Encodable {
            let op = "compileForOrigin"
            let origin: String
            let isSubframe: Bool
        }
        struct Reply: Decodable { let css: String }
        return try dispatch(Request(origin: origin, isSubframe: isSubframe), as: Reply.self).css
    }

    public func sanitizeCss(css: String) throws -> SanitizedCSSDTO {
        struct Request: Encodable {
            let op = "sanitizeCss"
            let css: String
        }
        return try dispatch(Request(css: css))
    }
}
