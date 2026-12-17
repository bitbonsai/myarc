import CoreGraphics
import MyArcCoreFFI
import MyArcFeatures
import XCTest

final class SpaceThemeColorPadTests: XCTestCase {
    func testPadCornersAndMidline() {
        XCTAssertEqual(SpaceThemeColorPad.color(at: CGPoint(x: 0, y: 0.5)), 0xFF0000)
        XCTAssertEqual(SpaceThemeColorPad.color(at: CGPoint(x: 1.0 / 3.0, y: 0.5)), 0x00FF00)
        XCTAssertEqual(SpaceThemeColorPad.color(at: CGPoint(x: 2.0 / 3.0, y: 0.5)), 0x0000FF)
        // Top edge is a pale tint, bottom edge a dark shade.
        XCTAssertEqual(SpaceThemeColorPad.color(at: CGPoint(x: 0, y: 0)), 0xFFCCCC)
        XCTAssertEqual(SpaceThemeColorPad.color(at: CGPoint(x: 0, y: 1)), 0x400000)
        // Out-of-range input is clamped.
        XCTAssertEqual(
            SpaceThemeColorPad.color(at: CGPoint(x: -2, y: 5)),
            SpaceThemeColorPad.color(at: CGPoint(x: 0, y: 1)))
    }

    func testPadRoundTrip() {
        for x in stride(from: 0.05, to: 0.95, by: 0.1) {
            for y in stride(from: 0.05, through: 0.95, by: 0.15) {
                let color = SpaceThemeColorPad.color(at: CGPoint(x: x, y: y))
                let point = SpaceThemeColorPad.point(for: color)
                XCTAssertEqual(Double(point.x), x, accuracy: 0.02, "x for \(x),\(y)")
                XCTAssertEqual(Double(point.y), y, accuracy: 0.02, "y for \(x),\(y)")
            }
        }
    }

    func testAngleFollowsStopVector() {
        let center = CGPoint(x: 0.5, y: 0.5)
        XCTAssertEqual(SpaceThemeColorPad.angle(from: center, to: CGPoint(x: 0.9, y: 0.5)), 0)
        XCTAssertEqual(SpaceThemeColorPad.angle(from: center, to: CGPoint(x: 0.5, y: 0.9)), 90)
        XCTAssertEqual(SpaceThemeColorPad.angle(from: center, to: CGPoint(x: 0.1, y: 0.5)), 180)
        XCTAssertEqual(SpaceThemeColorPad.angle(from: center, to: CGPoint(x: 0.5, y: 0.1)), 270)
        XCTAssertEqual(SpaceThemeColorPad.angle(from: center, to: center, fallback: 45), 45)
    }

    func testRocketSpaceIconUsesLucide() {
        XCTAssertEqual(SpaceIconCatalog.lucideGlyph(for: "rocket"), .rocket)
        XCTAssertNil(SpaceIconCatalog.lucideGlyph(for: "star"))
        XCTAssertNotEqual(SpaceIconCatalog.sfSymbol(for: "rocket"), "rocket.fill")
    }
}
