import CryptoKit
import Foundation
import Network

/// Rings the doorbell plugin on the Vita's home screen, which opens the
/// VitaDrop app there. The answer to its challenge proves this is the trusted
/// iPhone; the token itself is never sent. See receiver/src/domain/doorbell.h.
enum VitaDoorbell {
    enum Answer: Sendable, Equatable {
        case opening
        /// A game or another app is open, and it is left alone.
        case busy
        case failed
        /// No plugin, console asleep or elsewhere, or trust revoked.
        case silent
    }
    static let port = 8089

    static func ring(host: String, token: String, port: Int = port) async -> Answer {
        for _ in 0..<2 {
            let answer = await attempt(host: host, token: token, port: port)
            if answer != .silent || Task.isCancelled { return answer }
        }
        return .silent
    }

    static func response(to challenge: Data, token: String) -> Data {
        // The console keeps only this digest of the token, in trust.state.
        let key = SymmetricKey(data: Data(SHA256.hash(data: Data(token.utf8)).hexString.utf8))
        let mac = HMAC<SHA256>.authenticationCode(for: Data("VitaDrop doorbell".utf8) + challenge, using: key)
        return Data("VDRB1!".utf8) + Data(mac)
    }

    private static func attempt(host: String, token: String, port: Int) async -> Answer {
        guard let port = NWEndpoint.Port(rawValue: UInt16(port)) else { return .silent }
        let connection = NWConnection(host: NWEndpoint.Host(host), port: port, using: .udp)
        connection.start(queue: DispatchQueue(label: "VitaDrop.VitaDoorbell"))
        // Cancelling the connection ends a pending receive: the time limit.
        let limit = Task { try? await Task.sleep(for: .seconds(3)); connection.cancel() }
        defer { limit.cancel(); connection.cancel() }
        guard let challenge = await exchange(connection, Data("VDRB1?".utf8)),
              challenge.count == 22, challenge.starts(with: Data("VDRB1N".utf8)),
              let answer = await exchange(connection, response(to: Data(challenge.dropFirst(6)), token: token)),
              answer.count == 7, answer.starts(with: Data("VDRB1=".utf8)) else { return .silent }
        switch answer.last {
        case UInt8(ascii: "A"): return .opening
        case UInt8(ascii: "B"): return .busy
        default: return .failed
        }
    }

    private static func exchange(_ connection: NWConnection, _ message: Data) async -> Data? {
        connection.send(content: message, completion: .contentProcessed { _ in })
        return await withCheckedContinuation { continuation in
            connection.receiveMessage { data, _, _, _ in continuation.resume(returning: data) }
        }
    }
}
