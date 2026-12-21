import Foundation
import CryptoKit
import Observation

@MainActor @Observable
final class TransferStore {
    var device: PairedDevice?
    var record: TransferRecord?
    var progress: UInt64 = 0
    var bytesPerSecond: Double = 0
    private var timingStart: ContinuousClock.Instant?
    private var timingOffset: UInt64 = 0
    var message = "Pareie seu Vita para começar."
    var isBusy = false {
        didSet { if !isBusy, let sighting = pendingSighting { adopt(sighting) } }
    }
    /// An address seen during a transfer, applied once it ends.
    private var pendingSighting: VitaLocator.Sighting?
    var showNetworkSettings = false
    /// The paired Vita answered Bonjour on this network just now.
    var vitaNearby = false
    private let locator = VitaLocator()
    private var task: Task<Void, Never>?
    private let folder: URL
    private var recordURL: URL { folder.appendingPathComponent("transfer.json") }

    init() {
        folder = FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0].appendingPathComponent("VitaDrop", isDirectory: true)
        try? FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        device = DeviceKeychain.load()
        if let data = try? Data(contentsOf: recordURL), let stored = try? JSONDecoder().decode(TransferRecord.self, from: data) {
            record = stored
            if stored.complete { progress = stored.size }
            message = stored.complete ? "Arquivo recebido pelo Vita." : "Arquivo pronto para enviar ou retomar."
        } else if device != nil { message = "Vita pareado. Selecione um arquivo." }
        startLocating()
    }

    /// Follows the paired console by name: a new IP after a router restart or
    /// a different network no longer needs a new QR code.
    func startLocating() {
        pendingSighting = nil
        // An empty network reports nothing, so start from "not seen yet".
        vitaNearby = false
        guard let fingerprint = device?.fingerprint else { locator.stop(); return }
        locator.start(fingerprint: fingerprint) { [weak self] sighting in
            self?.adopt(sighting)
        } lost: { [weak self] in
            self?.vitaNearby = false
        }
    }

    private func adopt(_ sighting: VitaLocator.Sighting) {
        guard var current = device else { pendingSighting = nil; return }
        vitaNearby = true
        // The operation in flight keeps its address; the next one uses the new.
        guard !isBusy else { pendingSighting = sighting; return }
        pendingSighting = nil
        guard current.host != sighting.host || current.port != sighting.port else { return }
        current.host = sighting.host
        current.port = sighting.port
        do { try DeviceKeychain.save(current); device = current } catch { return }
    }

    func pair(_ raw: String) {
        guard !isBusy else { return }
        isBusy = true; showNetworkSettings = false; message = "Verificando a rede local…"
        task = Task {
            defer { isBusy = false }
            do {
                let descriptor = try PairingDescriptor(raw)
                let report = await LocalNetworkProbe.check(host: descriptor.host, port: descriptor.port)
                writeDiagnostic(report: report, error: nil)
                try Task.checkCancellation()
                guard report.connected else {
                    showNetworkSettings = true
                    if report.unsatisfiedReason == "localNetworkDenied" || report.state.contains("Local network prohibited") {
                        message = "O iOS bloqueou o acesso à rede local. Autorize o VitaDrop nos Ajustes."
                    } else {
                        message = "Não foi possível alcançar \(report.target). Confira se os aparelhos estão na mesma rede Wi-Fi."
                    }
                    return
                }
                message = "Aguardando confirmação no Vita…"
                do {
                    let paired = try await TransferClient.pair(descriptor)
                    try DeviceKeychain.save(paired)
                    device = paired
                    startLocating()
                    showNetworkSettings = false
                    message = "Vita pareado. Pronto para enviar."
                    writeDiagnostic(report: report, error: nil)
                } catch {
                    writeDiagnostic(report: report, error: error)
                    presentConnectionError(error)
                }
            } catch { presentConnectionError(error) }
        }
    }

    private func presentConnectionError(_ error: Error) {
        if Task.isCancelled { message = "Pareamento interrompido."; return }
        let code = (error as? URLError)?.code
        if code == .notConnectedToInternet || code == .cannotConnectToHost || code == .timedOut || code == .networkConnectionLost {
            showNetworkSettings = true
            message = "Não consegui conectar ao Vita. Confira o Wi-Fi e a permissão de Rede Local nos Ajustes."
        } else if code == .serverCertificateUntrusted || code == .serverCertificateHasUnknownRoot || code == .secureConnectionFailed {
            message = "Não foi possível verificar a identidade do Vita. Gere um QR novo e tente novamente."
        } else { message = error.localizedDescription }
    }

    private struct ConnectionDiagnostic: Codable {
        let report: LocalNetworkReport
        let errorDomain: String?
        let errorCode: Int?
        let errorPath: String?
        let underlyingDomain: String?
        let underlyingCode: Int?
        let errorDescription: String?
    }

    private func writeDiagnostic(report: LocalNetworkReport, error: Error?) {
        let nsError = error.map { $0 as NSError }
        let underlying = nsError?.userInfo[NSUnderlyingErrorKey] as? NSError
        let diagnostic = ConnectionDiagnostic(report: report, errorDomain: nsError?.domain, errorCode: nsError?.code,
                                              errorPath: nsError?.userInfo["_NSURLErrorNWPathKey"].map { String(describing: $0) },
                                              underlyingDomain: underlying?.domain, underlyingCode: underlying?.code,
                                              errorDescription: error?.localizedDescription)
        if let bytes = try? JSONEncoder().encode(diagnostic) {
            try? bytes.write(to: folder.appendingPathComponent("connection-diagnostic.json"), options: .atomic)
        }
    }

    func forget() {
        guard !isBusy else { return }
        do { try DeviceKeychain.remove(); device = nil; startLocating(); message = "Pareie o Vita novamente." }
        catch { message = error.localizedDescription }
    }

    func select(_ source: URL) {
        guard !isBusy, record == nil else { return }
        isBusy = true; message = "Preparando arquivo…"
        let directory = folder
        task = Task {
            defer { isBusy = false }
            do {
                let prepared = try await Task.detached(priority: .userInitiated) { try Self.importFile(source, into: directory) }.value
                do { try persist(prepared) } catch { try? FileManager.default.removeItem(at: directory.appendingPathComponent(prepared.localName)); throw error }
                record = prepared; progress = 0; message = "Arquivo pronto para enviar."
            } catch { message = error.localizedDescription }
        }
    }

    nonisolated static func importFile(_ source: URL, into folder: URL) throws -> TransferRecord {
        try LocalFileImporter.importFile(source, into: folder)
    }

    func updateLocation(_ path: String) {
        guard !isBusy, var completed = record, completed.complete, let device else { return }
        isBusy = true
        task = Task {
            defer { isBusy = false }
            do {
                let client = try await TransferClient(device: device).authorizedClient()
                try await client.relocate(completed, to: path)
                completed.remoteLocation = path
                try persist(completed)
                record = completed
                message = "Localização atualizada."
            } catch { message = error.localizedDescription }
        }
    }

    func selectDestination(_ path: String) {
        guard !isBusy, var pending = record, !pending.complete, pending.receiverFingerprint == nil else { return }
        pending.destination = path
        do { try persist(pending); record = pending }
        catch { message = error.localizedDescription }
    }

    func send() {
        guard !isBusy, var pending = record, !pending.complete, let device else { return }
        if let fingerprint = pending.receiverFingerprint, fingerprint != device.fingerprint { message = TransferError.differentDevice.localizedDescription; return }
        pending.receiverFingerprint = device.fingerprint
        do { try persist(pending); record = pending } catch { message = error.localizedDescription; return }
        bytesPerSecond = 0
        timingStart = nil
        isBusy = true; message = "Conectando ao Vita…"
        let file = folder.appendingPathComponent(pending.localName)
        let client = TransferClient(device: device)
        task = Task {
            defer { isBusy = false }
            do {
                message = "Conectando… Se o Vita pedir, aperte X."
                let result = try await client.sendResuming(pending, file: file) { state in
                    await self.updateProgress(state)
                }
                if result.complete {
                    pending.complete = true
                    try persist(pending)
                    record = pending
                    let archive = BatchRepository(database: folder.appendingPathComponent("batches.sqlite"))
                    try await archive.archive(pending)
                    message = "Arquivo recebido e verificado no Vita."
                    writeTransferDiagnostic(pending, error: nil)
                }
            } catch {
                message = Task.isCancelled ? "Pausado. Você pode retomar." : error.localizedDescription
                writeTransferDiagnostic(pending, error: message)
            }
        }
    }

    private struct TransferDiagnostic: Codable {
        let recordID: String
        let confirmedBytes: UInt64
        let complete: Bool
        let error: String?
        let bytesPerSecond: Double
    }

    private func writeTransferDiagnostic(_ record: TransferRecord, error: String?) {
        let diagnostic = TransferDiagnostic(recordID: record.id, confirmedBytes: progress,
                                            complete: record.complete, error: error, bytesPerSecond: bytesPerSecond)
        if let bytes = try? JSONEncoder().encode(diagnostic) {
            try? bytes.write(to: folder.appendingPathComponent("transfer-diagnostic.json"), options: .atomic)
        }
    }

    private func updateProgress(_ state: RemoteStatus) {
        let now = ContinuousClock.now
        if let start = timingStart, state.offset > timingOffset {
            let duration = start.duration(to: now).components
            let seconds = Double(duration.seconds) + Double(duration.attoseconds) / 1e18
            if seconds > 0.05 { bytesPerSecond = Double(state.offset - timingOffset) / seconds }
        } else {
            timingStart = now
            timingOffset = state.offset
        }
        progress = state.offset
        message = state.complete ? "Arquivo recebido e verificado." : state.offset == state.size ? "Verificando integridade no Vita…" : "Enviando arquivo…"
        if let record { writeTransferDiagnostic(record, error: nil) }
    }

    func pause() { task?.cancel() }
    func discard() {
        guard !isBusy, let record else { return }
        isBusy = true
        task = Task {
            defer { isBusy = false }
            do {
                if !record.complete, let fingerprint = record.receiverFingerprint {
                    guard let device, device.fingerprint == fingerprint else { throw TransferError.differentDevice }
                    try await TransferClient(device: device).discardPreservingDelivery(record)
                }
                if record.complete {
                    try await BatchRepository(database: folder.appendingPathComponent("batches.sqlite")).archive(record)
                }
                let file = folder.appendingPathComponent(record.localName)
                if FileManager.default.fileExists(atPath: file.path) { try FileManager.default.removeItem(at: file) }
                if FileManager.default.fileExists(atPath: recordURL.path) { try FileManager.default.removeItem(at: recordURL) }
                self.record = nil; progress = 0; message = "Selecione outro arquivo."
            } catch { message = error.localizedDescription }
        }
    }

    private func persist(_ record: TransferRecord) throws { try JSONEncoder().encode(record).write(to: recordURL, options: .atomic) }
}
