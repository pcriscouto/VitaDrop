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
        // Send a complete tree through the actual queue controller, including pending conflicts.
        try await exerciseQueue(device: device, client: managed)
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
