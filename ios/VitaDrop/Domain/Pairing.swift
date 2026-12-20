import Foundation

struct PairingDescriptor: Sendable {
    let host: String
    let port: Int
    let fingerprint: String
    let secret: String

    init(_ text: String) throws {
        guard let url = URLComponents(string: text.trimmingCharacters(in: .whitespacesAndNewlines)),
              url.scheme == "vitadrop", url.host == "pair", url.path.isEmpty,
              url.user == nil, url.password == nil, url.fragment == nil,
              let items = url.queryItems else { throw TransferError.invalidPairing }
        var fields: [String: String] = [:]
        for item in items {
            guard let value = item.value, fields[item.name] == nil else { throw TransferError.invalidPairing }
            fields[item.name] = value
        }
        guard fields.count == 5, fields["v"] == "1", let ip = fields["host"], Self.isLocalIPv4(ip),
              let port = fields["port"].flatMap(Int.init), (1...65535).contains(port),
              let fp = fields["fp"], Self.isHex(fp, count: 64),
              let secret = fields["secret"], Self.isHex(secret, count: 64) else { throw TransferError.invalidPairing }
        self.host = ip
        self.port = port
        self.fingerprint = fp
        self.secret = secret
    }

    static func isHex(_ value: String, count: Int) -> Bool {
        value.utf8.count == count && value.utf8.allSatisfy { (48...57).contains($0) || (97...102).contains($0) }
    }

    static func isLocalIPv4(_ value: String) -> Bool {
        let parts = value.split(separator: ".", omittingEmptySubsequences: false)
        guard parts.count == 4 else { return false }
        let bytes = parts.compactMap { part -> Int? in
            guard let n = Int(part), (0...255).contains(n), String(n) == part else { return nil }
            return n
        }
        guard bytes.count == 4 else { return false }
        switch (bytes[0], bytes[1]) {
        case (10, _), (192, 168), (169, 254), (172, 16...31): return true
        case (127, 0): return bytes[2] == 0 && bytes[3] == 1
        default: return false
        }
    }
}

struct PairedDevice: Codable, Equatable, Sendable {
    var host: String
    var port: Int
    let fingerprint: String
    let token: String
}

