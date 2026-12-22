import Foundation

struct TransferRecord: Codable, Identifiable, Equatable, Sendable {
    var id: String
    var name: String
    let size: UInt64
    let sha256: String
    let localName: String
    var destination: String? = nil
    var replaceHash: String? = nil
    var remoteLocation: String? = nil
    var remotePath: String { remoteLocation ?? ((destination ?? "ux0:/data/VitaDrop/received") + "/" + (destination == nil ? id + "-" + name : name)) }
    var complete: Bool = false
    var receiverFingerprint: String? = nil
    /// The person asked to send it and it still has to reach the Vita.
    var queued: Bool? = nil
}

struct RemoteStatus: Codable, Equatable, Sendable {
    let offset: UInt64
    let size: UInt64
    let complete: Bool
    var identical: Bool? = nil
    /// Largest block the receiver accepts; absent on receivers before 0.1.11.
    var blockMax: UInt64? = nil

    enum CodingKeys: String, CodingKey {
        case offset, size, complete, identical
        case blockMax = "block_max"
    }
}

