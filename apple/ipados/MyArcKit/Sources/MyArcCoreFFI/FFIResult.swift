import Foundation
import MyArcCoreC

public struct MyArcFFIError: LocalizedError, Sendable, Equatable {
    public let message: String
    public var errorDescription: String? { message }
}

func checked(_ value: String) throws -> String {
    guard !value.utf8.contains(0) else {
        throw MyArcFFIError(message: "A null byte would truncate the input to the core.")
    }
    return value
}

func makeHandle(_ create: (UnsafeMutablePointer<UnsafeMutablePointer<CChar>?>) throws -> OpaquePointer?)
    throws -> OpaquePointer
{
    var error: UnsafeMutablePointer<CChar>?
    defer { myarc_string_free(error) }
    guard let handle = try create(&error) else {
        throw MyArcFFIError(message: error.map { String(cString: $0) } ?? "Could not initialize the core.")
    }
    return handle
}

func consume(_ result: MyArcResult) throws -> String {
    defer { myarc_result_free(result) }
    if let error = result.error {
        throw MyArcFFIError(message: String(cString: error))
    }
    guard let data = result.data, let text = String(validatingCString: data) else {
        throw MyArcFFIError(message: "The core returned missing or invalid UTF-8 data.")
    }
    return text
}

func decode<T: Decodable>(_ result: MyArcResult, as: T.Type = T.self) throws -> T {
    let json = try consume(result)
    let decoder = JSONDecoder()
    decoder.keyDecodingStrategy = .convertFromSnakeCase
    do {
        return try decoder.decode(T.self, from: Data(json.utf8))
    } catch {
        throw MyArcFFIError(message: "Could not decode \(T.self) from the core: \(error)")
    }
}

func encode(_ request: some Encodable) throws -> String {
    do {
        return String(decoding: try JSONEncoder().encode(request), as: UTF8.self)
    } catch {
        throw MyArcFFIError(message: "Could not encode the core request: \(error)")
    }
}

struct Done: Decodable { let ok: Bool }
struct Changed: Decodable { let changed: Bool }

public struct MergeResultDTO<Report: Codable & Equatable & Sendable>: Codable, Equatable, Sendable {
    public let snapshotJson: String
    public let report: Report
}
