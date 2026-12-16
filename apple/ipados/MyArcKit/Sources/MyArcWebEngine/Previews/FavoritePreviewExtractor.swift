import Foundation

public struct MailPreviewMessage: Identifiable, Equatable, Sendable {
    public var id: Int { index }
    public let index: Int
    public let sender: String
    public let subject: String
    public let snippet: String
    public let time: String
    public let unread: Bool

    public init(
        index: Int,
        sender: String,
        subject: String,
        snippet: String,
        time: String,
        unread: Bool
    ) {
        self.index = index
        self.sender = sender
        self.subject = subject
        self.snippet = snippet
        self.time = time
        self.unread = unread
    }
}

public struct CalendarPreviewEvent: Identifiable, Equatable, Sendable {
    public var id: Int { index }
    public let index: Int
    public let title: String
    public let startMinute: Int
    public let endMinute: Int
    public let timeLabel: String
    public let joinURL: URL?
    public let accentRGB24: UInt32

    public init(
        index: Int,
        title: String,
        startMinute: Int,
        endMinute: Int,
        timeLabel: String,
        joinURL: URL?,
        accentRGB24: UInt32
    ) {
        self.index = index
        self.title = title
        self.startMinute = startMinute
        self.endMinute = endMinute
        self.timeLabel = timeLabel
        self.joinURL = joinURL
        self.accentRGB24 = accentRGB24
    }
}

public enum FavoritePreviewPayload: Equatable, Sendable {
    case mail(kind: PreviewKind, messages: [MailPreviewMessage])
    case calendar(currentMinute: Int, events: [CalendarPreviewEvent])
}

public enum MailRowAction: String, Sendable {
    case open, reply, delete
}

@MainActor
public final class FavoritePreviewExtractor {
    public init() {}

    public func extract(from tab: WebTabController) async -> FavoritePreviewPayload? {
        guard let kind = detectedKind(in: tab) else { return nil }
        switch kind {
        case .gmail, .hey:
            let script = kind == .gmail ? PreviewScripts.readInbox : PreviewScripts.readHey
            guard let result = await evaluate(script, in: tab),
                let rows = result as? [Any]
            else { return nil }
            return .mail(kind: kind, messages: Self.parseMessages(rows))
        case .calendar:
            guard let result = await evaluate(PreviewScripts.readCalendar, in: tab),
                let root = result as? [String: Any]
            else { return nil }
            let minute = min(max(Self.intValue(root["minute"]) ?? 0, 0), 1439)
            let events = Self.parseEvents(Self.dictionaries(root["events"]))
            return .calendar(currentMinute: minute, events: events)
        }
    }

    public func openMailRow(
        index: Int,
        kind: PreviewKind,
        action: MailRowAction,
        in tab: WebTabController
    ) async -> Bool {
        guard index >= 0, detectedKind(in: tab) == kind else { return false }
        let script: String
        switch kind {
        case .gmail:
            script =
                "return typeof globalThis.myarcOpenGmailRow === 'function' ? globalThis.myarcOpenGmailRow(index, action) : false"
        case .hey:
            guard action == .open else { return false }
            script =
                "return typeof globalThis.myarcOpenHeyRow === 'function' ? globalThis.myarcOpenHeyRow(index) : false"
        case .calendar:
            return false
        }
        guard let result = await evaluate(
            script,
            arguments: ["index": index, "action": action.rawValue],
            in: tab
        ) else { return false }
        return Self.boolValue(result)
    }

    public func composeMail(kind: PreviewKind, in tab: WebTabController) async {
        guard detectedKind(in: tab) == kind else { return }
        switch kind {
        case .gmail:
            _ = await evaluate(PreviewScripts.composeGmail, in: tab)
        case .hey:
            _ = await evaluate(PreviewScripts.composeHey, in: tab)
        case .calendar:
            return
        }
    }

    public func openCalendarEvent(index: Int, in tab: WebTabController) async -> Bool {
        guard index >= 0, detectedKind(in: tab) == .calendar else { return false }
        let script =
            "return typeof globalThis.myarcOpenCalendarEvent === 'function' ? globalThis.myarcOpenCalendarEvent(index) : false"
        guard let result = await evaluate(script, arguments: ["index": index], in: tab) else {
            return false
        }
        return Self.boolValue(result)
    }

    public func createCalendarEvent(in tab: WebTabController) async {
        guard detectedKind(in: tab) == .calendar else { return }
        _ = await evaluate(PreviewScripts.createCalendarEvent, in: tab)
    }

    public func pollHeyUnreadCount(in tab: WebTabController) async -> UInt32? {
        guard detectedKind(in: tab) == .hey,
            let result = await evaluate(PreviewScripts.heyUnreadCount, in: tab),
            let count = Self.intValue(result)
        else { return nil }
        return UInt32(clamping: min(max(count, 0), 999))
    }

    static func validatedJoinURL(_ raw: String?) -> URL? {
        guard let raw else { return nil }
        let trimmed = raw.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty, trimmed.count <= 120,
            !trimmed.contains(where: { $0.isWhitespace || $0.isNewline }),
            let components = URLComponents(string: trimmed),
            components.scheme?.lowercased() == "https",
            components.user == nil,
            components.password == nil,
            components.port == nil,
            let host = components.host?.lowercased(),
            isAllowedMeetingHost(host)
        else { return nil }
        return components.url
    }

    private static func isAllowedMeetingHost(_ host: String) -> Bool {
        switch host {
        case "meet.google.com", "zoom.us", "teams.microsoft.com", "teams.live.com":
            return true
        default:
            return host.hasSuffix(".zoom.us") && host.count > ".zoom.us".count
        }
    }

    private func detectedKind(in tab: WebTabController) -> PreviewKind? {
        guard tab.hasCommittedDocument else { return nil }
        return PreviewKind.detect(for: tab.committedURL)
    }

    private func evaluate(_ expression: String, in tab: WebTabController) async -> Any? {
        try? await tab.evaluateInPreviewWorld(PreviewScripts.invocation(expression))
    }

    private func evaluate(
        _ body: String,
        arguments: [String: Any],
        in tab: WebTabController
    ) async -> Any? {
        try? await tab.evaluateInPreviewWorld(body, arguments: arguments)
    }

    private static func parseMessages(_ raw: [Any]) -> [MailPreviewMessage] {
        var messages: [MailPreviewMessage] = []
        var seenIndices = Set<Int>()
        for entry in raw {
            guard messages.count < 20 else { break }
            guard let row = entry as? [String: Any],
                let index = intValue(row["index"]),
                index >= 0,
                seenIndices.insert(index).inserted
            else { continue }
            let sender = clean(row["sender"], maxLength: 160)
            let subject = clean(row["subject"], maxLength: 160)
            guard !sender.isEmpty || !subject.isEmpty else { continue }
            var snippet = clean(row["snippet"], maxLength: 160)
            if let first = snippet.first, first == "-" || first == "–" {
                snippet = String(snippet.dropFirst()).trimmingCharacters(in: .whitespaces)
            }
            messages.append(
                MailPreviewMessage(
                    index: index,
                    sender: sender,
                    subject: subject,
                    snippet: snippet,
                    time: clean(row["time"], maxLength: 60),
                    unread: boolValue(row["unread"])
                )
            )
        }
        return messages
    }

    private static func parseEvents(_ raw: [[String: Any]]) -> [CalendarPreviewEvent] {
        var events: [CalendarPreviewEvent] = []
        var seenIndices = Set<Int>()
        for row in raw {
            guard events.count < 8 else { break }
            guard let index = intValue(row["index"]),
                index >= 0,
                seenIndices.insert(index).inserted,
                let start = intValue(row["start"]),
                let end = intValue(row["end"]),
                start >= 0,
                start < 1440,
                end > start,
                end <= 1440
            else { continue }
            let title = clean(row["title"], maxLength: 120)
            let accentRaw = UInt32(truncatingIfNeeded: intValue(row["accent"]) ?? 0x6699EE) & 0xFFFFFF
            events.append(
                CalendarPreviewEvent(
                    index: index,
                    title: title.isEmpty ? "Event" : title,
                    startMinute: start,
                    endMinute: end,
                    timeLabel: clean(row["time"], maxLength: 60),
                    joinURL: validatedJoinURL(row["join"] as? String),
                    accentRGB24: accentRaw == 0 ? 0x6699EE : accentRaw
                )
            )
        }
        return events
    }

    private static func dictionaries(_ value: Any?) -> [[String: Any]] {
        guard let array = value as? [Any] else { return [] }
        return array.compactMap { $0 as? [String: Any] }
    }

    private static func boolValue(_ value: Any?) -> Bool {
        if let number = value as? NSNumber { return number.boolValue }
        if let bool = value as? Bool { return bool }
        return false
    }

    private static func intValue(_ value: Any?) -> Int? {
        if let number = value as? NSNumber { return number.intValue }
        if let int = value as? Int { return int }
        if let double = value as? Double { return Int(double) }
        return nil
    }

    private static func clean(_ value: Any?, maxLength: Int) -> String {
        guard let raw = value as? String else { return "" }
        let bounded = String(raw.prefix(maxLength * 4))
        var filtered = ""
        for scalar in bounded.unicodeScalars {
            let v = scalar.value
            let disallowed =
                CharacterSet.controlCharacters.contains(scalar)
                || (0x202A...0x202E).contains(v)
                || (0x2028...0x2029).contains(v)
                || (0x2066...0x2069).contains(v)
            if disallowed {
                filtered.append(" ")
            } else {
                filtered.append(contentsOf: String(scalar))
            }
        }
        var text =
            filtered.replacingOccurrences(of: "\\s+", with: " ", options: .regularExpression)
            .trimmingCharacters(in: .whitespacesAndNewlines)
        if text.count > maxLength {
            text = String(text.prefix(maxLength)).trimmingCharacters(in: .whitespacesAndNewlines)
        }
        return text
    }
}
