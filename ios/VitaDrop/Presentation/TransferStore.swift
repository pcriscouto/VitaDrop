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
        didSet { if oldValue && !isBusy { workEnded() } }
    }
    /// An address seen during a transfer, applied once it ends.
    private var pendingSighting: VitaLocator.Sighting?
    var showNetworkSettings = false
    /// The paired Vita answered Bonjour on this network just now.
    var vitaNearby = false
    private let locator = VitaLocator()
    private var checks: [VitaLocator.Sighting: Task<Void, Never>] = [:]
    /// Several files at a time. It lives here, not in its screen, so the
    /// queue keeps going when that screen closes.
    private(set) var queue: BatchViewModel?
    var working: Bool { isBusy || queue?.busy == true }
    /// Automatic tries since the person last acted or something was delivered.
    private var automaticTries = 0
    private static let triesLimit = 5
    private var task: Task<Void, Never>?
    private var doorbell: Task<Void, Never>?
    private(set) var ringing = false
    private let inbox = SharedInbox()
    private var queueLoaded = false
    /// Not tried again until the person returns to the app.
    private var refusedShares: Set<String> = []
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
        openQueue()
        startLocating()
    }

    private func openQueue() {
        guard let device else { queue = nil; return }
        let model = BatchViewModel(device: device)
        model.onIdle = { [weak self] in self?.workEnded() }
        model.onUnreachable = { [weak self] in self?.lostContact() }
        model.onManualSend = { [weak self] in self?.automaticTries = 0 }
        model.onPause = { [weak self] in self.map { $0.automaticTries = Self.triesLimit } }
        queue = model
        queueLoaded = false
        Task {
            await model.load()
            guard queue === model else { return }
            queueLoaded = true
            takeShared()
            deliverQueued()
        }
    }

    private func workEnded() {
        if let sighting = pendingSighting { adopt(sighting) }
        takeShared()
        deliverQueued()
    }

    /// One share at a time; the end of each one calls for the next.
    private func takeShared() {
        guard let inbox else { return }
        let waiting = inbox.waiting().filter { !refusedShares.contains($0.lastPathComponent) }
        guard let entry = waiting.first else { return }
        guard let queue else {
            message = "Há arquivos compartilhados esperando. Pareie seu Vita para enviar."
            return
        }
        guard queueLoaded, !working else { return }
        queue.receive(entry, from: inbox) { [weak self] in
            self?.refusedShares.insert(entry.lastPathComponent)
            if let text = self?.queue?.message { self?.message = text }
        }
    }

    /// Sends what is waiting, one thing at a time, while the Vita is around.
    /// iOS suspends the app in the background, so this runs with it open.
    private func deliverQueued() {
        guard vitaNearby, !working, automaticTries < Self.triesLimit else { return }
        if let record, record.queued == true, !record.complete {
            automaticTries += 1
            send(automatic: true)
        } else if let batch = queue?.firstQueued {
            automaticTries += 1
            queue?.send(batch.id, automatic: true)
        }
    }

    /// Something is waiting and the Vita is not serving: ask the plugin on its
    /// home screen to open VitaDrop there. Bonjour then finds it as usual.
    private func watchDoorbell() {
        doorbell?.cancel()
        guard device != nil else { return }
        doorbell = Task {
            // Bonjour first: with the app already open there is nothing to ring.
            try? await Task.sleep(for: .seconds(2))
            while !Task.isCancelled {
                if !vitaNearby, !working, automaticTries < Self.triesLimit, hasQueued { await ringDoorbell() }
                try? await Task.sleep(for: .seconds(10))
            }
        }
    }

    /// The person asks for it, with or without something to send.
    func openVita() {
        guard device != nil, !working, !ringing else { return }
        automaticTries = 0
        doorbell?.cancel()
        doorbell = Task {
            message = "Chamando o Vita…"
            await ringDoorbell(asked: true)
            if !Task.isCancelled { watchDoorbell() }
        }
    }

    private func ringDoorbell(asked: Bool = false) async {
        guard let device else { return }
        ringing = true
        defer { ringing = false }
        let answer = await VitaDoorbell.ring(host: device.host, token: device.token)
        writeDoorbellDiagnostic(answer, asked: asked)
        guard !Task.isCancelled, !working, self.device == device else { return }
        let prefix = hasQueued ? "Na fila. " : ""
        switch answer {
        case .opening:
            automaticTries += 1
            announce("Abrindo o VitaDrop no Vita…", always: asked)
            if await waitForApp(device) {
                if asked, !hasQueued { message = "O VitaDrop está aberto no Vita." }
            } else if !Task.isCancelled, !vitaNearby, !working {
                announce(prefix + "O Vita recebeu o chamado, mas o VitaDrop não apareceu. Veja a tela do Vita.", always: asked)
            }
        case .busy:
            announce(prefix + "Há outro app aberto no Vita. Feche-o para o VitaDrop abrir.", always: asked)
        case .failed:
            automaticTries += 1
            announce(prefix + "O Vita não conseguiu abrir o VitaDrop. Abra-o por lá.", always: asked)
        case .silent:
            if asked { message = "O Vita não respondeu. Confira se ele está ligado, no Wi-Fi e com a campainha ativa." }
        }
    }

    private struct DoorbellDiagnostic: Codable {
        let date: Date
        let answer: String
        let asked: Bool
        let queued: Bool
    }

    private func writeDoorbellDiagnostic(_ answer: VitaDoorbell.Answer, asked: Bool) {
        let url = folder.appendingPathComponent("doorbell-diagnostic.json")
        let decoder = JSONDecoder(), encoder = JSONEncoder()
        decoder.dateDecodingStrategy = .iso8601
        encoder.dateEncodingStrategy = .iso8601
        var history = (try? Data(contentsOf: url)).flatMap { try? decoder.decode([DoorbellDiagnostic].self, from: $0) } ?? []
        history.append(DoorbellDiagnostic(date: .now, answer: String(describing: answer), asked: asked, queued: hasQueued))
        try? encoder.encode(Array(history.suffix(20))).write(to: url, options: .atomic)
    }

    /// Bonjour usually reports the app first; some routers drop it, so the
    /// saved address is tried as well.
    private func waitForApp(_ device: PairedDevice) async -> Bool {
        for _ in 0..<10 {
            try? await Task.sleep(for: .seconds(2))
            guard !Task.isCancelled else { return false }
            if vitaNearby || working { return true }
            let report = await LocalNetworkProbe.check(host: device.host, port: device.port, seconds: 2)
            guard !Task.isCancelled, self.device == device else { return false }
            if vitaNearby || working { return true }
            if report.connected { arrived(); return true }
        }
        return false
    }

    private var recordQueued: Bool { record.map { $0.queued == true && !$0.complete } ?? false }
    private var hasQueued: Bool { recordQueued || queue?.firstQueued != nil }
    private func announce(_ text: String, always: Bool) {
        if recordQueued || always { message = text }
        if queue?.firstQueued != nil { queue?.message = text }
    }

    /// The Vita went away mid-way: forget it and look again shortly.
    private func lostContact() {
        vitaNearby = false
        watchDoorbell()
        Task {
            try? await Task.sleep(for: .seconds(5))
            if !working && !vitaNearby { startLocating() }
        }
    }

    func returnedToForeground() {
        automaticTries = 0
        refusedShares = []
        takeShared()
        startLocating()
    }

    /// Follows the paired console by name: a new IP after a router restart or
    /// a different network no longer needs a new QR code.
    func startLocating() {
        pendingSighting = nil
        checks.values.forEach { $0.cancel() }
        checks = [:]
        // An empty network reports nothing, so start from "not seen yet".
        vitaNearby = false
        watchDoorbell()
        guard let fingerprint = device?.fingerprint else { locator.stop(); return }
        locator.start(fingerprint: fingerprint) { [weak self] sighting in
            self?.adopt(sighting)
        } lost: { [weak self] in
            self?.vitaNearby = false
        }
    }

    private func adopt(_ sighting: VitaLocator.Sighting) {
        // The operation in flight keeps its address; the next one uses the new.
        guard !working else { pendingSighting = sighting; return }
        pendingSighting = nil
        guard let current = device, checks[sighting] == nil else { return }
        if current.host == sighting.host && current.port == sighting.port { arrived(); return }
        // Anyone on the network can announce the public fingerprint. The saved
        // address changes only for the console that holds the certificate.
        var candidate = current
        candidate.host = sighting.host
        candidate.port = sighting.port
        let proposed = candidate
        checks[sighting] = Task {
            for _ in 0..<4 {
                do {
                    let proven = try await TransferClient(device: proposed).provesIdentity()
                    guard !Task.isCancelled else { return }
                    checks[sighting] = nil
                    if proven { move(to: proposed, from: current, sighting) }
                    return
                } catch {
                    // Busy with someone's block, or gone; an impostor ends here too.
                    guard !Task.isCancelled, TransferError.isUnreachable(error) else { break }
                    try? await Task.sleep(for: .seconds(5))
                }
            }
            if !Task.isCancelled { checks[sighting] = nil }
        }
    }

    private func move(to proposed: PairedDevice, from previous: PairedDevice, _ sighting: VitaLocator.Sighting) {
        guard device == previous else { return }
        guard !working else { pendingSighting = sighting; return }
        do { try DeviceKeychain.save(proposed); device = proposed } catch { return }
        queue?.follow(proposed)
        arrived()
    }

    private func arrived() {
        vitaNearby = true
        deliverQueued()
    }

    func pair(_ raw: String) {
        guard !working else { return }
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
                    automaticTries = 0
                    openQueue()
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
        guard !working else { return }
        do { try DeviceKeychain.remove(); device = nil; queue = nil; startLocating(); message = "Pareie o Vita novamente." }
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

    func send(automatic: Bool = false) {
        guard !working, var pending = record, !pending.complete, let device else { return }
        if let fingerprint = pending.receiverFingerprint, fingerprint != device.fingerprint { message = TransferError.differentDevice.localizedDescription; return }
        if !automatic { automaticTries = 0 }
        pending.receiverFingerprint = device.fingerprint
        // Kept on disk: a send the person asked for survives the app closing.
        pending.queued = true
        do { try persist(pending); record = pending } catch { message = error.localizedDescription; return }
        bytesPerSecond = 0
        timingStart = nil
        isBusy = true; message = "Procurando o Vita…"
        let file = folder.appendingPathComponent(pending.localName)
        let client = TransferClient(device: device)
        task = Task {
            defer { isBusy = false }
            do {
                // Always: a Vita seen a moment ago may have closed the app since,
                // and retrying for a minute would keep the doorbell waiting.
                let report = await LocalNetworkProbe.check(host: device.host, port: device.port, seconds: 4)
                try Task.checkCancellation()
                if !report.connected { throw URLError(.cannotConnectToHost) }
                message = "Conectando… Se o Vita pedir, aperte X."
                let result = try await client.sendResuming(pending, file: file) { state in
                    await self.updateProgress(state)
                }
                if result.complete {
                    pending.complete = true
                    pending.queued = nil
                    try persist(pending)
                    record = pending
                    automaticTries = 0
                    let archive = BatchRepository(database: folder.appendingPathComponent("batches.sqlite"))
                    try await archive.archive(pending)
                    message = "Arquivo recebido e verificado no Vita."
                    writeTransferDiagnostic(pending, error: nil)
                }
            } catch {
                if !Task.isCancelled && TransferError.isUnreachable(error) {
                    message = "Na fila. O envio continua quando o Vita aparecer, com o VitaDrop aberto no iPhone."
                    lostContact()
                } else {
                    if !pending.complete { pending.queued = nil; try? persist(pending); record = pending }
                    message = Task.isCancelled ? "Pausado. Você pode retomar." : error.localizedDescription
                }
                writeTransferDiagnostic(pending, error: message)
            }
        }
    }

    func leaveQueue() {
        guard !isBusy, var waiting = record, waiting.queued == true else { return }
        waiting.queued = nil
        do { try persist(waiting); record = waiting; message = "Fora da fila. Envie quando quiser." }
        catch { message = error.localizedDescription }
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

    /// Pausing one thing must not start the next in line.
    func pause() { automaticTries = Self.triesLimit; task?.cancel() }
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
