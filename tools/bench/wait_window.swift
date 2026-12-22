import CoreGraphics
import Foundation

guard CommandLine.arguments.count >= 2, let targetPid = Int32(CommandLine.arguments[1]) else {
    fputs("usage: wait_window <pid> [timeout_ms]\n", stderr)
    exit(2)
}
let timeoutMs = CommandLine.arguments.count >= 3 ? (Double(CommandLine.arguments[2]) ?? 15000.0) : 15000.0
let start = DispatchTime.now().uptimeNanoseconds

while true {
    if let list = CGWindowListCopyWindowInfo([.optionAll, .excludeDesktopElements], kCGNullWindowID) as? [[String: Any]] {
        for win in list {
            guard let ownerPid = win[kCGWindowOwnerPID as String] as? Int32, ownerPid == targetPid else { continue }
            guard let layer = win[kCGWindowLayer as String] as? Int, layer == 0 else { continue }
            if let bounds = win[kCGWindowBounds as String] as? [String: Any],
               let w = bounds["Width"] as? Double,
               let h = bounds["Height"] as? Double,
               w >= 300, h >= 200 {
                let elapsedMs = Double(DispatchTime.now().uptimeNanoseconds - start) / 1_000_000.0
                print(String(format: "%.1f", elapsedMs))
                exit(0)
            }
        }
    }
    let elapsedMs = Double(DispatchTime.now().uptimeNanoseconds - start) / 1_000_000.0
    if elapsedMs >= timeoutMs {
        fputs("timeout\n", stderr)
        exit(1)
    }
    usleep(2000)
}
