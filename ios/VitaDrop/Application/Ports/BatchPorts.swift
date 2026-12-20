import Foundation

protocol BatchPersistence: Sendable {
    func load() async throws -> [TransferBatch]
    func save(_ batch: TransferBatch) async throws
    func archive(_ record: TransferRecord) async throws
}

protocol VitaRemote: Sendable {
    func authorize() async throws -> any VitaRemote
    func sendResuming(_ record: TransferRecord, file: URL,
                      progress: @escaping @Sendable (RemoteStatus) async -> Void) async throws -> RemoteStatus
    func makeDirectory(_ path: String) async throws
    func directories(_ path: String, offset: Int) async throws -> DirectoryPage
    func fileInfo(_ path: String) async throws -> RemoteFileInfo
    func discardPreservingDelivery(_ record: TransferRecord) async throws
    func relocate(_ record: TransferRecord, to location: String) async throws
}
