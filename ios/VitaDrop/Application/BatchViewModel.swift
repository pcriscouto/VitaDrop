import Foundation
import Observation

@MainActor @Observable
final class BatchViewModel {
    var batches: [TransferBatch] = []
    var destination = "ux0:/data/VitaDrop/received"
    var busy = false {
        didSet { if oldValue && !busy { onIdle?() } }
    }
    var message = ""
    private(set) var device: PairedDevice
    /// Work ended; and, separately, the Vita stopped answering.
    var onIdle: (() -> Void)?
    var onUnreachable: (() -> Void)?
    var onPause: (() -> Void)?
    var onManualSend: (() -> Void)?
    private let repository: any BatchPersistence
    private let suppliedRemote: (any VitaRemote)?
    private var remote: any VitaRemote { suppliedRemote ?? TransferClient(device: device) }
    private let staging: URL
    private var task: Task<Void, Never>?
    enum ConflictChoice { case skip, replace, keepBoth }

    init(device: PairedDevice, root: URL? = nil, remote: (any VitaRemote)? = nil, repository: (any BatchPersistence)? = nil) {
        self.device = device
        let root = root ?? FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0].appendingPathComponent("VitaDrop")
        staging = root.appendingPathComponent("batch-files")
        try? FileManager.default.createDirectory(at: staging, withIntermediateDirectories: true)
        self.repository = repository ?? BatchRepository(database: root.appendingPathComponent("batches.sqlite"))
        suppliedRemote = remote
    }
    /// The same console at a new address.
    func follow(_ device: PairedDevice) {
        guard !busy, device.fingerprint == self.device.fingerprint else { return }
        self.device = device
    }
    var firstQueued: TransferBatch? { batches.first { $0.queued == true } }
    func load() async {
        // Reloading under a running send would swap the items it is updating.
        guard !busy else { return }
        do {
            let legacy = staging.deletingLastPathComponent().appendingPathComponent("transfer.json")
            if let data = try? Data(contentsOf: legacy), let record = try? JSONDecoder().decode(TransferRecord.self, from: data) {
                try await repository.archive(record)
            }
            let stored = try await repository.load().filter { $0.fingerprint == device.fingerprint }
            if !busy { batches = stored }
        }
        catch { message = error.localizedDescription }
    }
    func add(_ sources: [URL]) {
        guard !busy else { return }
        busy = true
        message = "Preparando arquivos…"
        let target = destination, fingerprint = device.fingerprint, staging = staging
        task = Task {
            defer { busy = false }
            do {
                let batch = try await Task.detached { try BatchImporter.prepare(sources, destination: target, fingerprint: fingerprint, staging: staging) }.value
                do { try await repository.save(batch) }
                catch {
                    for item in batch.items {
                        if let record = item.record { try? FileManager.default.removeItem(at: staging.appendingPathComponent(record.localName)) }
                    }
                    throw error
                }
                batches.append(batch)
                message = "Fila preparada."
            } catch { message = error.localizedDescription }
        }
    }
    /// Takes one share from the share sheet, already meant to be sent. The
    /// share's name is the batch's, so a repeat after a crash is harmless.
    func receive(_ entry: URL, from inbox: SharedInbox, failed: @escaping () -> Void) {
        guard !busy else { return }
        let id = entry.lastPathComponent
        if batches.contains(where: { $0.id == id }) { inbox.remove(entry); return }
        busy = true
        message = "Preparando arquivos…"
        let target = destination, fingerprint = device.fingerprint, staging = staging
        task = Task {
            defer { busy = false }
            do {
                let items = try await Task.detached {
                    try BatchImporter.prepare(try inbox.files(in: entry), destination: target, fingerprint: fingerprint, staging: staging).items
                }.value
                let batch = TransferBatch(id: id, destination: target, fingerprint: fingerprint, items: items, queued: true)
                do { try await repository.save(batch) }
                catch {
                    for item in items {
                        if let record = item.record { try? FileManager.default.removeItem(at: staging.appendingPathComponent(record.localName)) }
                    }
                    throw error
                }
                batches.append(batch)
                inbox.remove(entry)
                message = "Fila preparada."
            } catch {
                message = "O que você compartilhou não entrou na fila. " + error.localizedDescription
                if case TransferError.fileTooLarge = error { inbox.remove(entry) }
                failed()
            }
        }
    }
    func send(_ id: String, automatic: Bool = false) {
        guard !busy, let index = batches.firstIndex(where: { $0.id == id }) else { return }
        if !automatic { onManualSend?() }
        busy = true
        message = "Conectando… Se o Vita pedir, aperte X."
        task = Task {
            defer { busy = false }
            do {
                batches[index].queued = true
                try await repository.save(batches[index])
                let client = try await remote.authorize()
                for itemIndex in batches[index].items.indices {
                    try Task.checkCancellation()
                    let state = batches[index].items[itemIndex].state
                    guard state != .verified && state != .identical && state != .skipped && state != .pending else { continue }
                    batches[index].items[itemIndex].state = .sending
                    try await repository.save(batches[index])
                    let item = batches[index].items[itemIndex]
                    do {
                        var finalState: QueueState = .verified
                        if let record = item.record {
                            let result = try await client.sendResuming(record, file: staging.appendingPathComponent(record.localName)) { status in
                                await self.update(index, itemIndex, status.offset)
                            }
                            guard result.complete else { throw TransferError.invalidReply }
                            if result.identical == true { finalState = .identical }
                        } else {
                            try await client.makeDirectory(batches[index].destination + "/" + item.relativePath)
                        }
                        batches[index].items[itemIndex].state = finalState
                        batches[index].items[itemIndex].error = nil
                    } catch TransferError.remote(409) {
                        batches[index].items[itemIndex].state = .pending
                        batches[index].items[itemIndex].error = "Já existe uma versão diferente no destino."
                        if let record = item.record, let destination = record.destination {
                            let info = try? await client.fileInfo(destination + "/" + record.name)
                            batches[index].items[itemIndex].existingHash = info?.sha256
                        }
                    } catch {
                        let waiting = !Task.isCancelled && TransferError.isUnreachable(error)
                        batches[index].items[itemIndex].state = waiting ? .waiting : .failed
                        batches[index].items[itemIndex].error = waiting ? nil : error.localizedDescription
                        try await repository.save(batches[index])
                        if Task.isCancelled || error is URLError { throw error }
                    }
                    try await repository.save(batches[index])
                    if batches[index].items[itemIndex].state == .verified || batches[index].items[itemIndex].state == .identical,
                       let record = batches[index].items[itemIndex].record {
                        try? FileManager.default.removeItem(at: staging.appendingPathComponent(record.localName))
                    }
                }
                batches[index].queued = nil
                try await repository.save(batches[index])
                message = batches[index].finished == batches[index].items.count ? "Tudo entregue." : "Fila atualizada. Confira as pendências."
            } catch {
                if !Task.isCancelled && TransferError.isUnreachable(error) {
                    message = "Na fila. Continua quando o Vita aparecer, com o VitaDrop aberto no iPhone."
                    onUnreachable?()
                } else {
                    batches[index].queued = nil
                    try? await repository.save(batches[index])
                    message = Task.isCancelled ? "Pausado." : error.localizedDescription
                }
            }
        }
    }
    private func update(_ batch: Int, _ item: Int, _ offset: UInt64) {
        batches[batch].items[item].confirmed = offset
    }
    func updateLocation(batchID: String, itemID: String, path: String) {
        guard !busy, let b = batches.firstIndex(where: { $0.id == batchID }),
              let i = batches[b].items.firstIndex(where: { $0.id == itemID }),
              var record = batches[b].items[i].record else { return }
        busy = true
        Task {
            defer { busy = false }
            do {
                let client = try await remote.authorize()
                try await client.relocate(record, to: path)
                record.remoteLocation = path
                batches[b].items[i].record = record
                try await repository.save(batches[b])
            } catch { message = error.localizedDescription }
        }
    }
    func pause() { onPause?(); task?.cancel() }
    func leaveQueue(_ id: String) {
        guard !busy, let index = batches.firstIndex(where: { $0.id == id }) else { return }
        batches[index].queued = nil
        message = ""
        let batch = batches[index]
        Task { try? await repository.save(batch) }
    }
    func resolve(_ batch: String, _ item: String, _ choice: ConflictChoice, all: Bool) {
        guard !busy, let b = batches.firstIndex(where: { $0.id == batch }) else { return }
        busy = true
        task = Task {
            defer { busy = false }
            do {
                let client = try await remote.authorize()
                for i in batches[b].items.indices where batches[b].items[i].state == .pending && (all || batches[b].items[i].id == item) {
                    if choice == .skip {
                        batches[b].items[i].state = .skipped
                    } else if var record = batches[b].items[i].record, let destination = record.destination {
                        try await client.discardPreservingDelivery(record)
                        record.id = UUID().uuidString.replacingOccurrences(of: "-", with: "").lowercased()
                        batches[b].items[i].confirmed = 0
                        switch choice {
                        case .replace:
                            guard let hash = batches[b].items[i].existingHash else { continue }
                            record.replaceHash = hash
                        case .keepBoth:
                            var existing = Set<String>(), offset = 0
                            while true {
                                let page = try await client.directories(destination, offset: offset)
                                existing.formUnion(page.entries.map { $0.name.lowercased() })
                                if !page.more { break }
                                offset = page.next
                            }
                            let ext = (record.name as NSString).pathExtension
                            let stem = (record.name as NSString).deletingPathExtension
                            var suffix = 2
                            while true {
                                let candidate = stem + " (\(suffix))" + (ext.isEmpty ? "" : "." + ext)
                                guard candidate.utf8.count <= 120 else { throw TransferError.invalidName }
                                if !existing.contains(candidate.lowercased()) { record.name = candidate; break }
                                suffix += 1
                            }
                            record.replaceHash = nil
                        case .skip: break
                        }
                        batches[b].items[i].record = record
                        batches[b].items[i].state = .waiting
                    }
                    batches[b].items[i].error = nil
                    try await repository.save(batches[b])
                }
            } catch { message = error.localizedDescription }
        }
    }
}

