import Foundation

struct RemoteEntry: Decodable, Identifiable, Sendable {
    let nameHex: String
    let directory: Bool
    let size: UInt64
    let writable: Bool
    var id: String { nameHex }
    var name: String {
        let chars = Array(nameHex)
        guard chars.count.isMultiple(of: 2) else { return "Nome inválido" }
        var bytes: [UInt8] = []
        for index in stride(from: 0, to: chars.count, by: 2) {
            guard let byte = UInt8(String(chars[index...index + 1]), radix: 16) else { return "Nome inválido" }
            bytes.append(byte)
        }
        return String(bytes: bytes, encoding: .utf8) ?? "Nome inválido"
    }
}

struct DirectoryPage: Decodable, Sendable {
    let entries: [RemoteEntry]
    let next: Int
    let more: Bool
}

struct RemoteFileInfo: Decodable, Sendable {
    let size: UInt64
    let sha256: String
}
