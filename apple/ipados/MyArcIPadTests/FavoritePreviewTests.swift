import MyArcCoreFFI
import MyArcStorage
@testable import MyArcWebEngine
import WebKit
import XCTest

@MainActor
final class FavoritePreviewTests: XCTestCase {
    private struct Harness {
        let tab: WebTabController
        let pool: WebViewPool
        let session: ProfileSession
    }

    private func makeHarness() throws -> Harness {
        let root = FileManager.default.temporaryDirectory
            .appendingPathComponent("myarc-preview-tests-\(UUID().uuidString)", isDirectory: true)
        addTeardownBlock { try? FileManager.default.removeItem(at: root) }

        let registry = try ProfileRegistry(rootURL: root)
        let session = registry.activeSession
        let spaceId = session.sidebarSnapshot.currentSpace.id
        let itemId = try session.workspace.addTemporaryItem(spaceId: spaceId)
        try session.refreshSnapshot()

        let pool = WebViewPool()
        let tab = try XCTUnwrap(
            pool.liveTab(for: itemId, in: session, initialURL: nil, createIfNeeded: true)
        )
        return Harness(tab: tab, pool: pool, session: session)
    }

    private func waitUntil(
        timeout: TimeInterval = 5.0,
        _ condition: @escaping @MainActor () async -> Bool
    ) async -> Bool {
        let deadline = Date().addingTimeInterval(timeout)
        while Date() < deadline {
            if await condition() {
                return true
            }
            try? await Task.sleep(nanoseconds: 25_000_000)
        }
        return await condition()
    }

    private func loadFixture(
        _ html: String,
        baseURL: URL,
        title: String,
        in tab: WebTabController
    ) async -> Bool {
        tab.webView.frame = CGRect(x: 0, y: 0, width: 390, height: 844)
        tab.loadHTMLString(html, baseURL: baseURL)
        return await waitUntil {
            tab.hasCommittedDocument
                && !tab.webView.isLoading
                && tab.presentation.title == title
                && tab.presentation.currentURL?.host?.lowercased() == baseURL.host?.lowercased()
        }
    }

    func testPreviewKindDetectStrictHostAndScheme() {
        XCTAssertEqual(
            PreviewKind.detect(for: URL(string: "https://mail.google.com/mail/u/0/#inbox")),
            .gmail
        )
        XCTAssertEqual(
            PreviewKind.detect(for: URL(string: "https://calendar.google.com/calendar/u/0/r")),
            .calendar
        )
        XCTAssertEqual(
            PreviewKind.detect(for: URL(string: "https://app.hey.com/topics")),
            .hey
        )

        XCTAssertNil(PreviewKind.detect(for: nil))
        XCTAssertNil(PreviewKind.detect(for: URL(string: "http://mail.google.com/")))
        XCTAssertNil(PreviewKind.detect(for: URL(string: "http://calendar.google.com/")))
        XCTAssertNil(PreviewKind.detect(for: URL(string: "http://app.hey.com/")))
        XCTAssertNil(PreviewKind.detect(for: URL(string: "https://mail.google.com.evil.test/")))
        XCTAssertNil(PreviewKind.detect(for: URL(string: "https://calendar.google.com.evil.test/")))
        XCTAssertNil(PreviewKind.detect(for: URL(string: "https://app.hey.com.evil.test/")))
        XCTAssertNil(PreviewKind.detect(for: URL(string: "https://sub.mail.google.com/")))
        XCTAssertNil(PreviewKind.detect(for: URL(string: "https://evil.test/mail.google.com")))
        XCTAssertNil(PreviewKind.detect(for: URL(string: "https://example.com/")))
    }

    func testGmailFixtureExtractsMessageAndInvokesIsolatedWorldHandler() async throws {
        let harness = try makeHarness()
        let html = """
        <!doctype html>
        <html>
        <head>
          <meta charset="utf-8">
          <title>Inbox - Gmail</title>
          <style>
            body { width: 360px; }
            table { width: 340px; }
            td { padding: 4px; }
          </style>
        </head>
        <body>
          <table>
            <tr class="zA zE" id="thread-1">
              <td class="yW"><span name="Alice Example">Alice Example</span></td>
              <td class="bog">Quarterly plan</td>
              <td class="xW"><span title="Mon, 08 Dec 2026 09:30:00 GMT">9:30 AM</span></td>
              <td class="y2">- Snippet text for the plan</td>
            </tr>
          </table>
          <script>
            window.__gmailClicks = 0;
            window.__gmailSpoofed = false;
            window.myarcOpenGmailRow = () => {
              window.__gmailSpoofed = true;
              return false;
            };
            document.addEventListener('click', event => {
              if (event.target && event.target.closest && event.target.closest('tr.zA')) {
                window.__gmailClicks += 1;
              }
            }, true);
          </script>
        </body>
        </html>
        """
        let baseURL = try XCTUnwrap(URL(string: "https://mail.google.com/"))
        let loaded = await loadFixture(
            html, baseURL: baseURL, title: "Inbox - Gmail", in: harness.tab)
        XCTAssertTrue(loaded)

        let extractor = FavoritePreviewExtractor()
        let payload = await extractor.extract(from: harness.tab)
        guard case .some(.mail(let kind, let messages)) = payload else {
            XCTFail("Expected Gmail mail payload, got \(String(describing: payload))")
            return
        }
        XCTAssertEqual(kind, .gmail)
        XCTAssertEqual(messages.count, 1)
        let message = try XCTUnwrap(messages.first)
        XCTAssertEqual(message.sender, "Alice Example")
        XCTAssertEqual(message.subject, "Quarterly plan")
        XCTAssertEqual(message.snippet, "Snippet text for the plan")
        XCTAssertEqual(message.time, "9:30 AM")
        XCTAssertTrue(message.unread)

        let opened = await extractor.openMailRow(
            index: message.index, kind: .gmail, action: .open, in: harness.tab)
        XCTAssertTrue(opened)
        let clicks = try await harness.tab.webView.evaluateJavaScript("window.__gmailClicks")
        let clickCount = (clicks as? NSNumber)?.intValue ?? (clicks as? Int) ?? -1
        XCTAssertEqual(clickCount, 1)
        let spoofed = try await harness.tab.webView.evaluateJavaScript("window.__gmailSpoofed")
        let spoofedFlag: Bool
        if let number = spoofed as? NSNumber {
            spoofedFlag = number.boolValue
        } else {
            spoofedFlag = spoofed as? Bool ?? true
        }
        XCTAssertFalse(spoofedFlag)
    }

    func testHEYFixtureExtractsRowsAndExactUnreadCount() async throws {
        let harness = try makeHarness()
        let html = """
        <!doctype html>
        <html>
        <head>
          <meta charset="utf-8">
          <title>Imbox - HEY</title>
          <style>
            body { width: 360px; }
            .posting__body { display: block; width: 320px; min-height: 64px; padding: 6px; }
          </style>
        </head>
        <body>
          <div class="posting__body" data-posting-id="posting-1">
            <span class="posting__sender">Maya</span>
            <a class="posting__link" href="/topics/t1"><h2 class="posting__title">First thread</h2></a>
            <span class="posting__status posting__status--unseen"></span>
            <p class="posting__summary">Summary one</p>
            <time>9:00</time>
          </div>
          <div class="posting__body" data-posting-id="posting-2">
            <span class="posting__sender">Noah</span>
            <a class="posting__link" href="/topics/t2"><h2 class="posting__title">Second thread</h2></a>
            <p class="posting__summary">Summary two</p>
            <time>8:00</time>
          </div>
        </body>
        </html>
        """
        let baseURL = try XCTUnwrap(URL(string: "https://app.hey.com/"))
        let loaded = await loadFixture(
            html, baseURL: baseURL, title: "Imbox - HEY", in: harness.tab)
        XCTAssertTrue(loaded)

        let extractor = FavoritePreviewExtractor()
        let payload = await extractor.extract(from: harness.tab)
        guard case .some(.mail(let kind, let messages)) = payload else {
            XCTFail("Expected HEY mail payload, got \(String(describing: payload))")
            return
        }
        XCTAssertEqual(kind, .hey)
        XCTAssertEqual(messages.count, 2)
        XCTAssertEqual(messages[0].sender, "Maya")
        XCTAssertEqual(messages[0].subject, "First thread")
        XCTAssertEqual(messages[0].snippet, "Summary one")
        XCTAssertTrue(messages[0].unread)
        XCTAssertEqual(messages[1].sender, "Noah")
        XCTAssertEqual(messages[1].subject, "Second thread")
        XCTAssertFalse(messages[1].unread)

        let unreadCount = await extractor.pollHeyUnreadCount(in: harness.tab)
        XCTAssertEqual(unreadCount, 1)

        let polled = await waitUntil { harness.tab.presentation.domUnreadCount == 1 }
        XCTAssertTrue(polled, "Expected didFinish HEY poll to set domUnreadCount; got \(harness.tab.presentation.domUnreadCount)")
    }

    func testCalendarFixtureExtractsEventAndRejectsNonAllowlistedJoinLink() async throws {
        let harness = try makeHarness()
        let hour = Calendar.current.component(.hour, from: Date())
        let firstMinute = min(hour, 18) * 60
        let startGood = firstMinute + 30
        let endGood = startGood + 60
        let startEvil = firstMinute + 60
        let endEvil = startEvil + 60
        func clock(_ minute: Int) -> String {
            String(format: "%02d:%02d", minute / 60, minute % 60)
        }
        let html = """
        <!doctype html>
        <html>
        <head>
          <meta charset="utf-8">
          <title>Calendar</title>
          <style>
            body { width: 360px; }
            .event { display: block; width: 300px; min-height: 48px; margin: 8px; padding: 6px; }
          </style>
        </head>
        <body>
          <div class="event" data-eventid="evt-good" role="button"
               aria-label="Today \(clock(startGood)) – \(clock(endGood))">
            <span data-event-title>Design review</span>
            <a href="https://meet.google.com/abc-defg-hij">Join</a>
          </div>
          <div class="event" data-eventid="evt-evil" role="button"
               aria-label="Today \(clock(startEvil)) – \(clock(endEvil))">
            <span data-event-title>Untrusted event</span>
            <a href="https://evil.test/meet">https://evil.test/meet</a>
          </div>
        </body>
        </html>
        """
        let baseURL = try XCTUnwrap(URL(string: "https://calendar.google.com/"))
        let loaded = await loadFixture(
            html, baseURL: baseURL, title: "Calendar", in: harness.tab)
        XCTAssertTrue(loaded)

        let extractor = FavoritePreviewExtractor()
        let payload = await extractor.extract(from: harness.tab)
        guard case .some(.calendar(let currentMinute, let events)) = payload else {
            XCTFail("Expected calendar payload, got \(String(describing: payload))")
            return
        }
        XCTAssertTrue((0..<1440).contains(currentMinute))
        XCTAssertEqual(events.count, 2)

        let good = try XCTUnwrap(events.first { $0.title == "Design review" })
        XCTAssertEqual(good.startMinute, startGood)
        XCTAssertEqual(good.endMinute, endGood)
        XCTAssertEqual(good.timeLabel, "\(clock(startGood)) – \(clock(endGood))")
        XCTAssertEqual(good.joinURL?.absoluteString, "https://meet.google.com/abc-defg-hij")

        let evil = try XCTUnwrap(events.first { $0.title == "Untrusted event" })
        XCTAssertNil(evil.joinURL)

        XCTAssertNotNil(
            FavoritePreviewExtractor.validatedJoinURL("https://meet.google.com/abc-defg-hij")
        )
        XCTAssertNotNil(
            FavoritePreviewExtractor.validatedJoinURL("https://us02web.zoom.us/j/123456")
        )
        XCTAssertNotNil(
            FavoritePreviewExtractor.validatedJoinURL("https://teams.microsoft.com/l/meetup-join/1")
        )
        XCTAssertNotNil(
            FavoritePreviewExtractor.validatedJoinURL("https://teams.live.com/meet/123")
        )
        XCTAssertNil(FavoritePreviewExtractor.validatedJoinURL("https://evil.test/meet"))
        XCTAssertNil(
            FavoritePreviewExtractor.validatedJoinURL("https://meet.google.com.evil.test/meet"))
        XCTAssertNil(
            FavoritePreviewExtractor.validatedJoinURL("https://user:pass@meet.google.com/meet"))
        XCTAssertNil(FavoritePreviewExtractor.validatedJoinURL("http://meet.google.com/meet"))
        XCTAssertNil(FavoritePreviewExtractor.validatedJoinURL("https://meet.google.com:8443/meet"))
    }
}
