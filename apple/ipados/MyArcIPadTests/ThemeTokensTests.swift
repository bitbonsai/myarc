import CoreGraphics
import MyArcCoreFFI
import MyArcFeatures
import SwiftUI
import XCTest

final class ThemeTokensTests: XCTestCase {
    func testDefaultDarkDuskTint() {
        let glass = SidebarTintEngine.tint(
            dark: true, theme: nil, color2: nil, grain: 0, angleDegrees: nil)
        XCTAssertEqual(glass.start, RGBA8(argb32: 0xD90F0D26))
        XCTAssertEqual(glass.end, RGBA8(argb32: 0xD9230D27))

        let solid = SidebarTintEngine.tint(
            dark: true, theme: nil, color2: nil, grain: 0, angleDegrees: nil, solid: true)
        XCTAssertEqual(solid.start, RGBA8(argb32: 0xF2151228))
        XCTAssertEqual(solid.end, RGBA8(argb32: 0xF2261229))
    }

    func testAgentDefaultTint() {
        let populated = SpaceThemeDTO(color: 0x1F2126, opacity: 100)
        let expectedDarkGlassStart = RGBA8(argb32: 0xD916181D)
        let expectedDarkGlassEnd = RGBA8(argb32: 0xD9202229)
        let expectedLightStart = RGBA8(argb32: 0xA6E4E5E9)
        let expectedLightEnd = RGBA8(argb32: 0xA6ECEEF2)

        let themes: [SpaceThemeDTO?] = [nil, populated]
        for theme in themes {
            let dark = SidebarTintEngine.tint(
                dark: true, theme: theme, color2: nil, grain: 0, angleDegrees: nil,
                isAgentDefault: true)
            XCTAssertEqual(dark.start, expectedDarkGlassStart)
            XCTAssertEqual(dark.end, expectedDarkGlassEnd)

            let light = SidebarTintEngine.tint(
                dark: false, theme: theme, color2: nil, grain: 0, angleDegrees: nil,
                isAgentDefault: true)
            XCTAssertEqual(light.start, expectedLightStart)
            XCTAssertEqual(light.end, expectedLightEnd)
        }

        let custom = SidebarTintEngine.tint(
            dark: true, theme: populated, color2: nil, grain: 0, angleDegrees: nil,
            isAgentDefault: false)
        XCTAssertNotEqual(custom.start, expectedDarkGlassStart)
        XCTAssertEqual(custom.start, RGBA8(argb32: 0xAA0C0D0F))
    }

    func testCustomThemeBlendAndOpacity() {
        let theme = SpaceThemeDTO(color: 0x2B2F5E, opacity: 70)
        let dark = SidebarTintEngine.tint(
            dark: true, theme: theme, color2: 0xC65C7A, grain: 0, angleDegrees: nil)
        XCTAssertEqual(dark.start, RGBA8(argb32: 0x77111326))
        XCTAssertEqual(dark.end, RGBA8(argb32: 0x776D3343))

        let light = SidebarTintEngine.tint(
            dark: false, theme: theme, color2: 0xC65C7A, grain: 0, angleDegrees: nil)
        XCTAssertEqual(light.start, RGBA8(argb32: 0x77AAACBF))
        XCTAssertEqual(light.end, RGBA8(argb32: 0x77DD9DAF))

        let solid = SidebarTintEngine.tint(
            dark: true, theme: theme, color2: 0xC65C7A, grain: 0, angleDegrees: nil, solid: true)
        XCTAssertEqual(solid.start.a, 161)
        XCTAssertEqual(solid.end.a, 161)

        let zero = SpaceThemeDTO(color: 0x2B2F5E, opacity: 0)
        let transparent = SidebarTintEngine.tint(
            dark: true, theme: zero, color2: nil, grain: 0, angleDegrees: nil)
        XCTAssertEqual(transparent.start.a, 0)
        XCTAssertEqual(transparent.end.a, 0)
    }

    func testGradientEndpoints() {
        let diagonal = SidebarTintEngine.gradientEndpoints(angleDegrees: nil)
        XCTAssertEqual(diagonal.0, UnitPoint(x: 0, y: 0))
        XCTAssertEqual(diagonal.1, UnitPoint(x: 1, y: 1))

        let horizontal = SidebarTintEngine.gradientEndpoints(angleDegrees: 0)
        XCTAssertEqual(horizontal.0.x, 0, accuracy: 0.0001)
        XCTAssertEqual(horizontal.0.y, 0.5, accuracy: 0.0001)
        XCTAssertEqual(horizontal.1.x, 1, accuracy: 0.0001)
        XCTAssertEqual(horizontal.1.y, 0.5, accuracy: 0.0001)

        let vertical = SidebarTintEngine.gradientEndpoints(angleDegrees: 90)
        XCTAssertEqual(vertical.0.x, 0.5, accuracy: 0.0001)
        XCTAssertEqual(vertical.0.y, 0, accuracy: 0.0001)
        XCTAssertEqual(vertical.1.x, 0.5, accuracy: 0.0001)
        XCTAssertEqual(vertical.1.y, 1, accuracy: 0.0001)
    }

    func testGrainTilesDeterministic() throws {
        for dark in [true, false] {
            let first = SidebarTintEngine.grainTileImage(dark: dark)
            let second = SidebarTintEngine.grainTileImage(dark: dark)
            XCTAssertEqual(first.width, 128)
            XCTAssertEqual(first.height, 128)
            let firstData = try XCTUnwrap(first.dataProvider?.data as Data?)
            let secondData = try XCTUnwrap(second.dataProvider?.data as Data?)
            XCTAssertEqual(firstData, secondData)
            XCTAssertEqual(firstData.count, 128 * 128 * 4)
        }
        let darkData = try XCTUnwrap(SidebarTintEngine.grainTileImage(dark: true).dataProvider?.data as Data?)
        let lightData = try XCTUnwrap(SidebarTintEngine.grainTileImage(dark: false).dataProvider?.data as Data?)
        XCTAssertNotEqual(darkData, lightData)
    }

    func testConcentricRadii() {
        XCTAssertEqual(MyArcRadii.concentric(outer: 20, inset: 8), 12)
        XCTAssertEqual(MyArcRadii.concentric(outer: 4, inset: 10), 0)
    }

    func testSpaceIconCatalog() {
        XCTAssertEqual(SpaceIconCatalog.sfSymbol(for: "star"), "star.fill")
        XCTAssertEqual(SpaceIconCatalog.sfSymbol(for: "unknown-icon"), SpaceIconCatalog.defaultSymbol)
        XCTAssertFalse(SpaceIconCatalog.pickerNamedIcons.isEmpty)
        XCTAssertFalse(SpaceIconCatalog.pickerEmojis.isEmpty)
    }
}
