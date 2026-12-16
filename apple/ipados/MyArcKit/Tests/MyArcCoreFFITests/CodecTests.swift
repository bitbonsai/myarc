import MyArcCoreFFI
import XCTest

final class CodecTests: XCTestCase {
    func testDropDestination() throws {
        let target = DropTargetDTO.folder(folderId: 7, before: 12)
        let data = try JSONEncoder().encode(target)
        XCTAssertEqual(try JSONDecoder().decode(DropTargetDTO.self, from: data), target)
    }

    func testNullByteIsNotTruncated() {
        XCTAssertThrowsError(try WorkspaceEngine.parseTitleBadge("(3)\0Inbox")) {
            XCTAssertTrue($0 is MyArcFFIError)
        }
    }
}
