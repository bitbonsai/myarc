import Foundation

public enum RegistrableDomain {
    private static let multiLabelPublicSuffixes: Set<String> = [
        "co.uk", "org.uk", "com.au", "co.jp", "com.br", "co.nz", "com.mx",
        "co.in", "gov.uk", "ac.uk", "github.io", "pages.dev", "vercel.app",
        "netlify.app",
    ]

    /// Extracts an eTLD+1 site key for Peek cross-site comparison (e.g. "docs.example.com" -> "example.com",
    /// "news.bbc.co.uk" -> "bbc.co.uk", IP/localhost -> host verbatim, invalid -> "").
    public static func siteKey(for url: URL) -> String {
        guard let rawHost = url.host, !rawHost.isEmpty else { return "" }
        var host = rawHost.lowercased()
        while host.hasSuffix(".") { host.removeLast() }
        guard !host.isEmpty else { return "" }
        if host == "localhost" || host.contains(":") || isIPv4(host) {
            return host
        }
        let labels = host.split(separator: ".", omittingEmptySubsequences: false).map(String.init)
        guard labels.allSatisfy({ !$0.isEmpty }) else { return "" }
        guard labels.count > 1 else { return host }
        if labels.count >= 3 {
            let lastTwo = labels.suffix(2).joined(separator: ".")
            if multiLabelPublicSuffixes.contains(lastTwo) {
                return labels.suffix(3).joined(separator: ".")
            }
        }
        return labels.suffix(2).joined(separator: ".")
    }

    private static func isIPv4(_ host: String) -> Bool {
        let parts = host.split(separator: ".", omittingEmptySubsequences: false)
        guard parts.count == 4 else { return false }
        return parts.allSatisfy { part in
            !part.isEmpty
                && part.allSatisfy { $0.isASCII && $0.isNumber }
                && Int(part).map { (0...255).contains($0) } == true
        }
    }
}
