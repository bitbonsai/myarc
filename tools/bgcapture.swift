// Background helpers for capture scripts: never activates the target app.
//   swift tools/bgcapture.swift key <pid> <combo>   e.g. cmd+t (posted to the PID)
//   swift tools/bgcapture.swift shot <pid> <out.png> [title] (all on-screen windows
//     of the PID, cropped to its largest window; works while other windows cover
//     it. With a title, only the PID's window with that title.)
//   swift tools/bgcapture.swift burst <pid> <outdir> <seconds> (every frame that
//     changes in the PID's largest window's area, all its windows included, as
//     numbered PNGs named with milliseconds since the start)
//   swift tools/bgcapture.swift screen <pid> <outdir> <seconds> (the same, for the
//     whole main display at half size with every app's windows, so a window
//     that covers the screen, such as the welcome's desktop dim, shows over
//     what it covers; the PID only has to exist)
//   swift tools/bgcapture.swift windows <pid> list (one line per on-screen
//     window of the PID, front to back: layer, alpha, size and origin in
//     points, so a check can tell a hidden welcome window from a dim)
//   swift tools/bgcapture.swift menu <pid> <item title> (presses the PID's menu
//     bar item with that title through Accessibility, which works while the app
//     stays in the background; the caller needs Accessibility permission)
//   swift tools/bgcapture.swift press <pid> <name> (presses the first element in
//     the PID's windows whose title or description is <name>, e.g. a sidebar
//     button, through Accessibility; "dump" as the name prints the tree instead)
import ApplicationServices
import CoreGraphics
import CoreImage
import CoreMedia
import Foundation
import ScreenCaptureKit

let args = CommandLine.arguments
guard args.count == 4 || args.count == 5, let pid = Int32(args[2]) else {
  FileHandle.standardError.write("usage: bgcapture.swift key|shot|burst|screen|windows|menu <pid> <arg> [title|seconds]\n".data(using: .utf8)!)
  exit(64)
}

let keyCodes: [String: CGKeyCode] = [
  "a": 0, "s": 1, "d": 2, "f": 3, "h": 4, "g": 5, "z": 6, "x": 7, "c": 8, "v": 9,
  "b": 11, "q": 12, "w": 13, "e": 14, "r": 15, "y": 16, "t": 17, "1": 18, "2": 19,
  "3": 20, "o": 31, "u": 32, "i": 34, "p": 35, "l": 37, "j": 38, "k": 40, "n": 45,
  "m": 46, "comma": 43, "return": 36, "tab": 48, "space": 49, "escape": 53,
  "down": 125, "up": 126,
]

func postKey(_ combo: String) {
  let parts = combo.lowercased().split(separator: "+").map(String.init)
  guard let name = parts.last, let code = keyCodes[name] else {
    FileHandle.standardError.write("unknown key in \(combo)\n".data(using: .utf8)!)
    exit(65)
  }
  var flags: CGEventFlags = []
  for mod in parts.dropLast() {
    switch mod {
    case "cmd": flags.insert(.maskCommand)
    case "ctrl": flags.insert(.maskControl)
    case "shift": flags.insert(.maskShift)
    case "alt": flags.insert(.maskAlternate)
    default: break
    }
  }
  let source = CGEventSource(stateID: .privateState)
  for down in [true, false] {
    let event = CGEvent(keyboardEventSource: source, virtualKey: code, keyDown: down)!
    event.flags = flags
    event.postToPid(pid)
    usleep(30_000)
  }
}

func shot(_ out: String) async throws {
  let content = try await SCShareableContent.excludingDesktopWindows(
    false, onScreenWindowsOnly: true)
  let title = args.count == 5 ? args[4] : nil
  let windows = content.windows.filter {
    $0.owningApplication?.processID == pid && $0.frame.width > 40 && $0.frame.height > 40
      && (title == nil || $0.title == title)
  }
  guard let main = windows.max(by: {
    $0.frame.width * $0.frame.height < $1.frame.width * $1.frame.height
  }) else {
    FileHandle.standardError.write("no on-screen window for pid \(pid)\n".data(using: .utf8)!)
    exit(66)
  }
  let display = content.displays.first { $0.frame.intersects(main.frame) } ?? content.displays[0]
  let filter = SCContentFilter(display: display, including: windows)
  let scale = CGFloat(filter.pointPixelScale)
  let config = SCStreamConfiguration()
  config.sourceRect = main.frame.offsetBy(dx: -display.frame.minX, dy: -display.frame.minY)
  config.width = Int(main.frame.width * scale)
  config.height = Int(main.frame.height * scale)
  config.showsCursor = false
  let image = try await SCScreenshotManager.captureImage(
    contentFilter: filter, configuration: config)
  let url = URL(fileURLWithPath: out) as CFURL
  guard let dest = CGImageDestinationCreateWithURL(url, "public.png" as CFString, 1, nil) else {
    exit(73)
  }
  CGImageDestinationAddImage(dest, image, nil)
  exit(CGImageDestinationFinalize(dest) ? 0 : 74)
}

final class FrameWriter: NSObject, SCStreamOutput {
  let dir: String
  let start = Date()
  let context = CIContext()
  let queue = DispatchQueue(label: "bgcapture.write")
  var count = 0

  init(dir: String) { self.dir = dir }

  func stream(_ stream: SCStream, didOutputSampleBuffer buffer: CMSampleBuffer,
              of type: SCStreamOutputType) {
    // Only complete frames carry new content; idle frames repeat the last one.
    guard type == .screen, buffer.isValid,
      let info = CMSampleBufferGetSampleAttachmentsArray(buffer, createIfNecessary: false)
        as? [[SCStreamFrameInfo: Any]],
      let raw = info.first?[.status] as? Int, SCFrameStatus(rawValue: raw) == .complete,
      let pixels = CMSampleBufferGetImageBuffer(buffer) else { return }
    let image = CIImage(cvPixelBuffer: pixels)
    guard let cg = context.createCGImage(image, from: image.extent) else { return }
    count += 1
    let name = String(format: "%@/frame-%04d-%06d.png", dir, count,
                      Int(Date().timeIntervalSince(start) * 1000))
    queue.async {
      let url = URL(fileURLWithPath: name) as CFURL
      guard let dest = CGImageDestinationCreateWithURL(url, "public.png" as CFString, 1, nil)
      else { return }
      CGImageDestinationAddImage(dest, cg, nil)
      CGImageDestinationFinalize(dest)
    }
  }
}

func burst(_ dir: String, seconds: Double) async throws {
  let content = try await SCShareableContent.excludingDesktopWindows(
    false, onScreenWindowsOnly: true)
  guard let app = content.applications.first(where: { $0.processID == pid }),
    let main = content.windows.filter({
      $0.owningApplication?.processID == pid && $0.frame.width > 40 && $0.frame.height > 40
    }).max(by: { $0.frame.width * $0.frame.height < $1.frame.width * $1.frame.height })
  else {
    FileHandle.standardError.write("no on-screen window for pid \(pid)\n".data(using: .utf8)!)
    exit(66)
  }
  let display = content.displays.first { $0.frame.intersects(main.frame) } ?? content.displays[0]
  // Every window of the app, so windows that show later are caught too.
  let filter = SCContentFilter(display: display, including: [app], exceptingWindows: [])
  let config = SCStreamConfiguration()
  config.sourceRect = main.frame.offsetBy(dx: -display.frame.minX, dy: -display.frame.minY)
  config.width = Int(main.frame.width)
  config.height = Int(main.frame.height)
  config.minimumFrameInterval = CMTime(value: 1, timescale: 120)
  config.queueDepth = 8
  config.showsCursor = false
  let writer = FrameWriter(dir: dir)
  let stream = SCStream(filter: filter, configuration: config, delegate: nil)
  try stream.addStreamOutput(writer, type: .screen,
                             sampleHandlerQueue: DispatchQueue(label: "bgcapture.frames"))
  try await stream.startCapture()
  print(String(format: "start=%.3f", writer.start.timeIntervalSince1970))
  try await Task.sleep(nanoseconds: UInt64(seconds * 1_000_000_000))
  try await stream.stopCapture()
  writer.queue.sync {}
  print("frames=\(writer.count) dir=\(dir)")
  exit(0)
}

func screenBurst(_ dir: String, seconds: Double) async throws {
  let content = try await SCShareableContent.excludingDesktopWindows(
    false, onScreenWindowsOnly: true)
  guard let display = content.displays.first(where: { $0.displayID == CGMainDisplayID() })
    ?? content.displays.first
  else {
    FileHandle.standardError.write("no display\n".data(using: .utf8)!)
    exit(66)
  }
  let filter = SCContentFilter(display: display, excludingWindows: [])
  let config = SCStreamConfiguration()
  config.width = display.width / 2
  config.height = display.height / 2
  config.minimumFrameInterval = CMTime(value: 1, timescale: 60)
  config.queueDepth = 8
  config.showsCursor = false
  let writer = FrameWriter(dir: dir)
  let stream = SCStream(filter: filter, configuration: config, delegate: nil)
  try stream.addStreamOutput(writer, type: .screen,
                             sampleHandlerQueue: DispatchQueue(label: "bgcapture.frames"))
  try await stream.startCapture()
  print(String(format: "start=%.3f", writer.start.timeIntervalSince1970))
  try await Task.sleep(nanoseconds: UInt64(seconds * 1_000_000_000))
  try await stream.stopCapture()
  writer.queue.sync {}
  print("frames=\(writer.count) dir=\(dir)")
  exit(0)
}

func children(_ element: AXUIElement) -> [AXUIElement] {
  var value: CFTypeRef?
  AXUIElementCopyAttributeValue(element, kAXChildrenAttribute as CFString, &value)
  return value as? [AXUIElement] ?? []
}

func findMenuItem(_ element: AXUIElement, _ title: String, depth: Int = 0) -> AXUIElement? {
  guard depth < 6 else { return nil }
  for child in children(element) {
    var value: CFTypeRef?
    AXUIElementCopyAttributeValue(child, kAXTitleAttribute as CFString, &value)
    if (value as? String) == title { return child }
    if let found = findMenuItem(child, title, depth: depth + 1) { return found }
  }
  return nil
}

func pressMenu(_ title: String) {
  guard AXIsProcessTrusted() else {
    FileHandle.standardError.write("grant Accessibility to this terminal first\n".data(using: .utf8)!)
    exit(67)
  }
  var bar: CFTypeRef?
  AXUIElementCopyAttributeValue(AXUIElementCreateApplication(pid), kAXMenuBarAttribute as CFString, &bar)
  guard let bar, let item = findMenuItem(bar as! AXUIElement, title) else {
    FileHandle.standardError.write("no menu item \(title) for pid \(pid)\n".data(using: .utf8)!)
    exit(68)
  }
  exit(AXUIElementPerformAction(item, kAXPressAction as CFString) == .success ? 0 : 69)
}

func attribute(_ element: AXUIElement, _ name: String) -> String {
  var value: CFTypeRef?
  AXUIElementCopyAttributeValue(element, name as CFString, &value)
  return value as? String ?? ""
}

func findNamed(_ element: AXUIElement, _ name: String, depth: Int = 0) -> AXUIElement? {
  guard depth < 40 else { return nil }
  let title = attribute(element, kAXTitleAttribute)
  let description = attribute(element, kAXDescriptionAttribute)
  if name == "dump" {
    print(String(repeating: " ", count: depth) + attribute(element, kAXRoleAttribute)
      + " title=\(title) desc=\(description)")
  } else if title == name || description == name {
    return element
  }
  for child in children(element) {
    if let found = findNamed(child, name, depth: depth + 1) { return found }
  }
  return nil
}

func press(_ name: String) {
  guard AXIsProcessTrusted() else { exit(67) }
  let app = AXUIElementCreateApplication(pid)
  AXUIElementSetAttributeValue(app, "AXManualAccessibility" as CFString, kCFBooleanTrue)
  usleep(500_000)
  var value: CFTypeRef?
  AXUIElementCopyAttributeValue(app, kAXWindowsAttribute as CFString, &value)
  for root in (value as? [AXUIElement] ?? []) + [app] {
    if let found = findNamed(root, name) {
      exit(AXUIElementPerformAction(found, kAXPressAction as CFString) == .success ? 0 : 69)
    }
  }
  if name == "dump" { exit(0) }
  FileHandle.standardError.write("nothing named \(name) for pid \(pid)\n".data(using: .utf8)!)
  exit(68)
}

switch args[1] {
case "press":
  press(args[3])
case "menu":
  pressMenu(args[3])
case "key":
  postKey(args[3])
case "shot":
  Task {
    do { try await shot(args[3]) } catch {
      FileHandle.standardError.write("capture failed: \(error)\n".data(using: .utf8)!)
      exit(1)
    }
  }
  dispatchMain()
case "burst":
  guard args.count == 5, let seconds = Double(args[4]) else { exit(64) }
  try? FileManager.default.createDirectory(atPath: args[3], withIntermediateDirectories: true)
  Task {
    do { try await burst(args[3], seconds: seconds) } catch {
      FileHandle.standardError.write("capture failed: \(error)\n".data(using: .utf8)!)
      exit(1)
    }
  }
  dispatchMain()
case "screen":
  guard args.count == 5, let seconds = Double(args[4]) else { exit(64) }
  try? FileManager.default.createDirectory(atPath: args[3], withIntermediateDirectories: true)
  Task {
    do { try await screenBurst(args[3], seconds: seconds) } catch {
      FileHandle.standardError.write("capture failed: \(error)\n".data(using: .utf8)!)
      exit(1)
    }
  }
  dispatchMain()
case "windows":
  let list =
    CGWindowListCopyWindowInfo([.optionOnScreenOnly], kCGNullWindowID) as? [[String: Any]] ?? []
  for info in list where (info[kCGWindowOwnerPID as String] as? Int32) == pid {
    let bounds = info[kCGWindowBounds as String] as? [String: CGFloat] ?? [:]
    let layer = info[kCGWindowLayer as String] as? Int ?? 0
    let alpha = info[kCGWindowAlpha as String] as? Double ?? 0
    print("layer=\(layer) alpha=\(String(format: "%.2f", alpha)) size=\(Int(bounds["Width"] ?? 0))x\(Int(bounds["Height"] ?? 0)) at=\(Int(bounds["X"] ?? 0)),\(Int(bounds["Y"] ?? 0))")
  }
default:
  exit(64)
}
