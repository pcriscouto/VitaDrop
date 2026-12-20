import Foundation
import SQLite3

actor BatchRepository {
    private let database: URL
    init(database: URL) { self.database = database }

    private func withDatabase<T>(_ work: (OpaquePointer) throws -> T) throws -> T {
        var db: OpaquePointer?
        guard sqlite3_open(database.path, &db) == SQLITE_OK, let db else {
            if let db { sqlite3_close(db) }
            throw CocoaError(.fileReadUnknown)
        }
        defer { sqlite3_close(db) }
        guard sqlite3_exec(db, "CREATE TABLE IF NOT EXISTS batches (id TEXT PRIMARY KEY, value BLOB NOT NULL)", nil, nil, nil) == SQLITE_OK else {
            throw CocoaError(.fileWriteUnknown)
        }
        return try work(db)
    }

    func load() throws -> [TransferBatch] {
        try withDatabase { db in
            var statement: OpaquePointer?
            guard sqlite3_prepare_v2(db, "SELECT value FROM batches ORDER BY rowid", -1, &statement, nil) == SQLITE_OK else { throw CocoaError(.fileReadUnknown) }
            defer { sqlite3_finalize(statement) }
            var batches: [TransferBatch] = []
            while true {
                let result = sqlite3_step(statement)
                if result == SQLITE_DONE { return batches }
                guard result == SQLITE_ROW, let bytes = sqlite3_column_blob(statement, 0) else { throw CocoaError(.fileReadUnknown) }
                let data = Data(bytes: bytes, count: Int(sqlite3_column_bytes(statement, 0)))
                batches.append(try JSONDecoder().decode(TransferBatch.self, from: data))
            }
        }
    }

    func archive(_ record: TransferRecord) throws {
        guard record.complete, let fingerprint = record.receiverFingerprint else { return }
        let id = "legacy-" + record.id
        if try load().contains(where: { $0.id == id }) { return }
        let item = QueueItem(id: record.id, relativePath: record.name, record: record,
                             state: .verified, confirmed: record.size)
        try save(TransferBatch(id: id, destination: record.destination ?? "ux0:/data/VitaDrop/received",
                               fingerprint: fingerprint, items: [item]))
    }

    func save(_ batch: TransferBatch) throws {
        let data = try JSONEncoder().encode(batch)
        try withDatabase { db in
            var statement: OpaquePointer?
            let sql = "INSERT INTO batches(id,value) VALUES(?,?) ON CONFLICT(id) DO UPDATE SET value=excluded.value"
            guard sqlite3_prepare_v2(db, sql, -1, &statement, nil) == SQLITE_OK else { throw CocoaError(.fileWriteUnknown) }
            defer { sqlite3_finalize(statement) }
            let transient = unsafeBitCast(-1, to: sqlite3_destructor_type.self)
            guard sqlite3_bind_text(statement, 1, batch.id, -1, transient) == SQLITE_OK else { throw CocoaError(.fileWriteUnknown) }
            let bound = data.withUnsafeBytes { sqlite3_bind_blob(statement, 2, $0.baseAddress, Int32($0.count), transient) }
            guard bound == SQLITE_OK, sqlite3_step(statement) == SQLITE_DONE else { throw CocoaError(.fileWriteUnknown) }
        }
    }
}

extension BatchRepository: BatchPersistence {}
