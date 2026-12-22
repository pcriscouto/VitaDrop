import Foundation

enum QueueState: String, Codable, Sendable {
    case waiting, sending, verified, identical, pending, skipped, failed
    var label: String {
        switch self {
        case .waiting: "Aguardando"
        case .sending: "Enviando"
        case .verified: "Verificado"
        case .identical: "Idêntico · envio dispensado"
        case .pending: "Pendente"
        case .skipped: "Ignorado"
        case .failed: "Interrompido"
        }
    }
}

struct QueueItem: Codable, Identifiable, Sendable {
    let id: String
    let relativePath: String
    var record: TransferRecord?
    var state: QueueState = .waiting
    var confirmed: UInt64 = 0
    var error: String?
    var existingHash: String?
}

struct TransferBatch: Codable, Identifiable, Sendable {
    let id: String
    let destination: String
    let fingerprint: String
    var items: [QueueItem]
    /// The person asked to send it and it still has to reach the Vita.
    var queued: Bool? = nil
    var size: UInt64 { items.reduce(0) { $0 + ($1.record?.size ?? 0) } }
    var confirmed: UInt64 { items.reduce(0) { $0 + $1.confirmed } }
    var pending: Int { items.filter { $0.state == .pending }.count }
    var finished: Int { items.filter { $0.state == .verified || $0.state == .identical || $0.state == .skipped }.count }
}
