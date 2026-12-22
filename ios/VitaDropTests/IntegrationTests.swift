import XCTest
import CryptoKit
@testable import VitaDrop

final class IntegrationTests: XCTestCase {
    func testPairingValidation() throws {
        let fp = String(repeating: "a", count: 64)
        let secret = String(repeating: "b", count: 64)
        XCTAssertNoThrow(try PairingDescriptor("vitadrop://pair?host=192.168.1.4&port=53481&fp=\(fp)&secret=\(secret)&v=1"))
        XCTAssertThrowsError(try PairingDescriptor("vitadrop://pair?host=8.8.8.8&port=53481&fp=\(fp)&secret=\(secret)&v=1"))
    }

    func testLocalFileImport() throws {
        let root = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString, isDirectory: true)
        try FileManager.default.createDirectory(at: root, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: root) }
        let source = root.appendingPathComponent("Arquivo de teste.bin")
        let content = Data("VitaDrop".utf8)
        try content.write(to: source)
        let imported = try TransferStore.importFile(source, into: root)
        XCTAssertEqual(imported.name, source.lastPathComponent)
        XCTAssertEqual(imported.size, UInt64(content.count))
        XCTAssertEqual(imported.sha256, SHA256.hash(data: content).hexString)
        XCTAssertEqual(try Data(contentsOf: root.appendingPathComponent(imported.localName)), content)
        XCTAssertEqual(try Data(contentsOf: source), content)
    }

    func testBatchTreeAndPersistence() async throws {
        let root = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        let source = root.appendingPathComponent("Aventura")
        let staging = root.appendingPathComponent("staging")
        try FileManager.default.createDirectory(at: source.appendingPathComponent("Vazia"), withIntermediateDirectories: true)
        try FileManager.default.createDirectory(at: staging, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: root) }
        for i in 0..<100 { try Data([UInt8(i)]).write(to: source.appendingPathComponent("Arquivo-\(i).bin")) }
        var batch = try BatchImporter.prepare([source], destination: "ux0:/data/Jogos", fingerprint: "test", staging: staging)
        XCTAssertEqual(batch.items.count, 102)
        XCTAssertTrue(batch.items.contains { $0.relativePath == "Aventura/Vazia" && $0.record == nil })
        batch.items[2].state = .pending
        let repository = BatchRepository(database: root.appendingPathComponent("queue.sqlite"))
        try await repository.save(batch)
        let restored = try await repository.load()
        XCTAssertEqual(restored.first?.pending, 1)
        XCTAssertEqual(restored.first?.size, 100)
        XCTAssertEqual(restored.first?.items[2].record?.destination, "ux0:/data/Jogos/Aventura")
    }

    /// A console that is away, then back.
    private actor Presence { var away = true; func set(_ value: Bool) { away = value }; func check() throws { if away { throw URLError(.cannotConnectToHost) } } }
    private struct ScriptedRemote: VitaRemote {
        let presence: Presence
        func authorize() async throws -> any VitaRemote { try await presence.check(); return self }
        func sendResuming(_ record: TransferRecord, file: URL, progress: @escaping @Sendable (RemoteStatus) async -> Void) async throws -> RemoteStatus {
            try await presence.check()
            return RemoteStatus(offset: record.size, size: record.size, complete: true)
        }
        func makeDirectory(_ path: String) async throws {}
        func directories(_ path: String, offset: Int) async throws -> DirectoryPage { DirectoryPage(entries: [], next: 0, more: false) }
        func fileInfo(_ path: String) async throws -> RemoteFileInfo { throw TransferError.remote(404) }
        func discardPreservingDelivery(_ record: TransferRecord) async throws {}
        func relocate(_ record: TransferRecord, to location: String) async throws {}
    }

    @MainActor
    func testQueueWaitsForTheVita() async throws {
        let root = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        try FileManager.default.createDirectory(at: root, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: root) }
        let source = root.appendingPathComponent("a.bin")
        try Data("a".utf8).write(to: source)
        let device = PairedDevice(host: "192.168.0.2", port: 1, fingerprint: String(repeating: "a", count: 64), token: "t")
        let presence = Presence()
        func settle(_ model: BatchViewModel) async throws { while model.busy { try await Task.sleep(for: .milliseconds(20)) } }
        let model = BatchViewModel(device: device, root: root, remote: ScriptedRemote(presence: presence))
        var lost = 0
        model.onUnreachable = { lost += 1 }
        model.add([source]); try await settle(model)
        let id = try XCTUnwrap(model.batches.first?.id)
        XCTAssertNil(model.firstQueued, "Nothing is queued before the person sends it")
        model.send(id); try await settle(model)
        XCTAssertEqual(model.firstQueued?.id, id)
        XCTAssertEqual(lost, 1)
        // The app closes and reopens: the request to send is still there.
        let reopened = BatchViewModel(device: device, root: root, remote: ScriptedRemote(presence: presence))
        await reopened.load()
        XCTAssertEqual(reopened.firstQueued?.id, id)
        await presence.set(false)
        reopened.send(id); try await settle(reopened)
        XCTAssertNil(reopened.firstQueued)
        XCTAssertEqual(reopened.batches.first?.finished, 1)
        // Leaving the queue is remembered as well.
        await presence.set(true)
        model.send(id); try await settle(model)
        model.leaveQueue(id)
        XCTAssertNil(model.firstQueued)
        // Batches saved by earlier versions have no such field.
        let old = Data(#"{"id":"x","destination":"d","fingerprint":"f","items":[]}"#.utf8)
        XCTAssertNil(try JSONDecoder().decode(TransferBatch.self, from: old).queued)
    }

    @MainActor
    func testSharedFilesJoinTheQueue() async throws {
        let root = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        try FileManager.default.createDirectory(at: root, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: root) }
        let inbox = SharedInbox(root: root.appendingPathComponent("Inbox"))
        XCTAssertEqual(inbox.waiting(), [])
        let source = root.appendingPathComponent("a.bin")
        try Data("a".utf8).write(to: source)
        let folder = try inbox.begin()
        try SharedInbox.place(source, named: "Fatura: junho.pdf", in: folder)
        try SharedInbox.place(source, named: "Fatura: junho.pdf", in: folder)
        XCTAssertEqual(inbox.waiting(), [], "a share still being copied was offered")
        XCTAssertEqual(inbox.waiting(now: .now.addingTimeInterval(90_000)), [])
        XCTAssertFalse(FileManager.default.fileExists(atPath: folder.path), "an abandoned share was kept")
        let second = try inbox.begin()
        try SharedInbox.place(source, named: "Fatura: junho.pdf", in: second)
        try SharedInbox.place(source, named: "Fatura: junho.pdf", in: second)
        try inbox.commit(second)
        let entry = try XCTUnwrap(inbox.waiting().first)
        // Whatever comes out of safeName, the importer must accept.
        for name in ["", "...", ".oculto", "a/b", " x ", "tab\tulado.txt", String(repeating: "ç", count: 200) + ".vpk",
                     "x." + String(repeating: "y", count: 200), "fim."] {
            let named = root.appendingPathComponent("nomes").appendingPathComponent(SharedInbox.safeName(name))
            try FileManager.default.createDirectory(at: named.deletingLastPathComponent(), withIntermediateDirectories: true)
            try Data("n".utf8).write(to: named)
            XCTAssertNoThrow(try LocalFileImporter.importFile(named, into: root), name)
        }
        let device = PairedDevice(host: "192.168.0.2", port: 1, fingerprint: String(repeating: "a", count: 64), token: "t")
        let presence = Presence()
        await presence.set(false)
        let model = BatchViewModel(device: device, root: root, remote: ScriptedRemote(presence: presence))
        func settle() async throws { while model.busy { try await Task.sleep(for: .milliseconds(20)) } }
        model.receive(entry, from: inbox) { XCTFail("refused") }; try await settle()
        XCTAssertEqual(model.firstQueued?.items.map(\.relativePath), ["Fatura- junho (2).pdf", "Fatura- junho.pdf"])
        XCTAssertEqual(inbox.waiting(), [])
        model.send(entry.lastPathComponent, automatic: true); try await settle()
        XCTAssertEqual(model.batches.first?.finished, 2)
        // The same share again, as after a crash before it was removed.
        try FileManager.default.createDirectory(at: entry, withIntermediateDirectories: true)
        model.receive(entry, from: inbox) { XCTFail("refused") }; try await settle()
        XCTAssertEqual(model.batches.count, 1)
        XCTAssertEqual(inbox.waiting(), [])
    }

    @MainActor
    private func exerciseQueue(device: PairedDevice, client: TransferClient) async throws {
        let root = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        let source = root.appendingPathComponent("Batch")
        try FileManager.default.createDirectory(at: source.appendingPathComponent("Empty"), withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: root) }
        let folder = "ux0:/data/Integration"
        try await client.makeDirectory(folder + "/Batch")
        for i in 0..<100 {
            let name = "File-\(i).bin"
            let data = Data([UInt8(i)])
            let file = source.appendingPathComponent(name)
            try data.write(to: file)
            if i < 8 {
                let prior = i < 5 ? data : Data([255])
                let input = root.appendingPathComponent("prior-\(i)")
                try prior.write(to: input)
                let record = TransferRecord(id: UUID().uuidString.replacingOccurrences(of: "-", with: "").lowercased(),
                                            name: name, size: UInt64(prior.count), sha256: SHA256.hash(data: prior).hexString,
                                            localName: input.lastPathComponent, destination: folder + "/Batch")
                _ = try await client.send(record, file: input) { _ in }
            }
        }
        let model = BatchViewModel(device: device, root: root)
        model.destination = folder
        model.add([source])
        while model.busy { try await Task.sleep(for: .milliseconds(100)) }
        XCTAssertEqual(model.batches.first?.items.count, 102)
        guard let id = model.batches.first?.id else { throw TransferError.invalidReply }
        model.send(id)
        while model.busy { try await Task.sleep(for: .milliseconds(100)) }
        XCTAssertEqual(model.batches.first?.pending, 3)
        XCTAssertEqual(model.batches.first?.items.filter { $0.state == .identical }.count, 5)
        XCTAssertEqual(model.batches.first?.finished, 99) // 97 files + the two directories.
        guard let pending = model.batches.first?.items.first(where: { $0.state == .pending }) else { throw TransferError.invalidReply }
        model.resolve(id, pending.id, .replace, all: true)
        while model.busy { try await Task.sleep(for: .milliseconds(100)) }
        model.send(id)
        while model.busy { try await Task.sleep(for: .milliseconds(100)) }
        XCTAssertEqual(model.batches.first?.finished, 102)
        for i in 0..<100 {
            let info = try await client.fileInfo(folder + "/Batch/File-\(i).bin")
            XCTAssertEqual(info.sha256, SHA256.hash(data: Data([UInt8(i)])).hexString)
        }
    }

    func testReceiverIntegration() async throws {
        let env = ProcessInfo.processInfo.environment
        guard let raw = env["VITADROP_TEST_QR"] else { throw XCTSkip("Run scripts/test-integration.py to supply an actual receiver.") }
        let descriptor = try PairingDescriptor(raw)
        let network = await LocalNetworkProbe.check(host: descriptor.host, port: descriptor.port)
        XCTAssertTrue(network.connected, "Actual TCP path to the test receiver must be reachable")
        let device = try await TransferClient.pair(descriptor)
        let client = try await TransferClient(device: device).authorizedClient()
        let size = UInt64(env["VITADROP_TEST_SIZE"] ?? "1073741824")!
        let id = "0123456789abcdef0123456789abcdef"
        let file = FileManager.default.temporaryDirectory.appendingPathComponent("VitaDropIntegration.bin")
        defer { try? FileManager.default.removeItem(at: file) }
        FileManager.default.createFile(atPath: file.path, contents: nil)
        let handle = try FileHandle(forWritingTo: file)
        var hash = SHA256(); let chunk = Data((0..<1048576).map { UInt8(truncatingIfNeeded: $0) })
        var remaining = size
        while remaining > 0 { let count = Int(min(remaining, UInt64(chunk.count))); let data = chunk.prefix(count); try handle.write(contentsOf: data); hash.update(data: data); remaining -= UInt64(count) }
        try handle.close()
        let record = TransferRecord(id: id, name: "integration.bin", size: size,
                                    sha256: hash.finalize().hexString, localName: file.lastPathComponent, receiverFingerprint: device.fingerprint)
        let partial = try await client.send(record, file: file, stopAfter: UInt64(TransferClient.blockSize)) { _ in }
        XCTAssertEqual(partial.offset, UInt64(TransferClient.blockSize)); XCTAssertFalse(partial.complete)
        let newClient = TransferClient(device: device, version: 2)
        if env["VITADROP_TEST_RESTART"] == "1" {
            let deadline = Date().addingTimeInterval(25)
            var sawOffline = false
            var recovered = false
            while Date() < deadline {
                do {
                    _ = try await newClient.authorizedClient()
                    let status = try await newClient.query(record)
                    if sawOffline {
                        XCTAssertEqual(status.offset, partial.offset)
                        recovered = true
                        break
                    }
                } catch {
                    sawOffline = true
                }
                try await Task.sleep(for: .milliseconds(150))
            }
            XCTAssertTrue(sawOffline && recovered, "Actual receiver restart must be observed by the Swift client")
        }
        let resumed = try await newClient.query(record)
        XCTAssertEqual(resumed.offset, partial.offset)
        let finished = try await newClient.send(record, file: file) { _ in }
        XCTAssertTrue(finished.complete); XCTAssertEqual(finished.offset, size)
        let duplicate = try await newClient.finish(record)
        XCTAssertTrue(duplicate.complete)
        try await newClient.discardPreservingDelivery(record)
        let preserved = try await newClient.query(record)
        XCTAssertTrue(preserved.complete)
        // Exercise the new Swift transport rather than only the Python HTTP fixture.
        let managed = try await newClient.authorizedClient()
        XCTAssertEqual(managed.version, 2)
        let folder = "ux0:/data/Integration"
        try await managed.makeDirectory(folder)
        let fixture = Data("Swift v2 fixture".utf8)
        let input = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        let downloaded = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        defer { try? FileManager.default.removeItem(at: input); try? FileManager.default.removeItem(at: downloaded) }
        try fixture.write(to: input)
        let managedRecord = TransferRecord(id: "123456789abcdef0123456789abcdef0", name: "test.bin",
                                          size: UInt64(fixture.count), sha256: SHA256.hash(data: fixture).hexString,
                                          localName: input.lastPathComponent, destination: folder)
        let managedResult = try await managed.send(managedRecord, file: input) { _ in }
        XCTAssertTrue(managedResult.complete)
        let entries = try await managed.directories(folder)
        XCTAssertEqual(entries.entries.first?.name, "test.bin")
        let moved = folder + "/moved.bin"
        try await managed.mutate("move", id: "aabbccddeeff00112233445566778899", source: managedRecord.remotePath, target: moved, hash: managedRecord.sha256)
        try await managed.relocate(managedRecord, to: moved)
        let movedState = try await managed.query(managedRecord)
        XCTAssertTrue(movedState.complete)
        try await managed.download(moved, to: downloaded)
        XCTAssertEqual(try Data(contentsOf: downloaded), fixture)
        let located = try await managed.locate(managedRecord)
        XCTAssertTrue(located.contains(moved))
        let copiedFolder = folder + "-copy"
        try await RemoteTreeOperation(client: managed).execute(operation: "copy", source: folder, target: copiedFolder)
        let copiedInfo = try await managed.fileInfo(copiedFolder + "/moved.bin")
        XCTAssertEqual(copiedInfo.sha256, managedRecord.sha256)
        try await RemoteTreeOperation(client: managed).execute(operation: "delete", source: copiedFolder, target: nil)
        do { _ = try await managed.directories(copiedFolder); XCTFail("Deleted directory remains") }
        catch TransferError.remote(404) {}
        // The trash, from the same client the screens use.
        let trashID = "0f0e0d0c0b0a09080706050403020100"
        try await managed.moveToTrash(folder, id: trashID)
        do { _ = try await managed.directories(folder); XCTFail("Trashed folder remains") }
        catch TransferError.remote(404) {}
        let trashed = try await managed.trash()
        XCTAssertEqual(trashed.first?.path, folder)
        XCTAssertEqual(trashed.first?.days, 7)
        try await managed.restoreTrashed(trashID)
        let restored = try await managed.fileInfo(moved)
        XCTAssertEqual(restored.sha256, managedRecord.sha256)
        let empty = try await managed.trash()
        XCTAssertTrue(empty.isEmpty)
        // Send a complete tree through the actual queue controller, including pending conflicts.
        try await exerciseQueue(device: device, client: managed)
        let proven = try await managed.provesIdentity()
        XCTAssertTrue(proven)
        let impostor = PairedDevice(host: device.host, port: device.port, fingerprint: String(repeating: "1", count: 64), token: device.token)
        do { _ = try await TransferClient(device: impostor).provesIdentity(); XCTFail("Another certificate was accepted") }
        catch { XCTAssertFalse(TransferError.isUnreachable(error), "An impostor must not look like a console that is away") }
        try await managed.endSession()
        do { _ = try await managed.directories(folder); XCTFail("Revoked session accepted") }
        catch TransferError.denied("session_required") {}
        let wrong = PairedDevice(host: device.host, port: device.port, fingerprint: String(repeating: "0", count: 64), token: device.token)
        do {
            var unbound = record; unbound.receiverFingerprint = nil
            _ = try await TransferClient(device: wrong).query(unbound)
            XCTFail("Wrong certificate accepted")
        } catch { XCTAssertEqual((error as NSError).domain, NSURLErrorDomain) }
    }
}
