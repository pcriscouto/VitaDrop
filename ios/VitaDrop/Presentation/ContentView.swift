import SwiftUI
import UniformTypeIdentifiers
import VisionKit

struct ContentView: View {
    let store: TransferStore
    @Environment(\.scenePhase) private var scenePhase
    @State private var showingImporter = false
    @State private var showingPairing = false
    @State private var showingDiscard = false
    @State private var showingForget = false
    @State private var showingDestination = false
    @State private var showingBatch = false
    @State private var showingExplorer = false
    @State private var showingLocate = false
    @State private var showingReceived = false

    private var fraction: Double {
        guard let record = store.record else { return 0 }
        if record.complete { return 1 }
        return Double(store.progress) / Double(max(record.size, 1))
    }
    private var verifying: Bool {
        guard let record = store.record else { return false }
        return store.isBusy && !record.complete && record.size > 0 && store.progress >= record.size
    }

    var body: some View {
        NavigationStack {
            ScrollView {
                VStack(spacing: 0) {
                    Hero(device: store.device)
                    VStack(spacing: 16) {
                        if store.device == nil {
                            ConnectionCard(device: nil, nearby: false, busy: store.isBusy, pair: { showingPairing = true }, forget: {})
                        }
                        transferCard
                        StatusLine(message: store.message, busy: store.isBusy)
                        if let queue = store.queue, let batch = queue.firstQueued {
                            QueueCard(batch: batch, sending: queue.busy) { showingBatch = true }
                        }
                        if store.showNetworkSettings, let settingsURL = URL(string: UIApplication.openSettingsURLString) {
                            Link("Abrir Ajustes do VitaDrop", destination: settingsURL)
                                .font(.subheadline.weight(.semibold)).frame(maxWidth: .infinity, alignment: .leading)
                        }
                        if store.device != nil {
                            ConnectionCard(device: store.device, nearby: store.vitaNearby, busy: store.working, ringing: store.ringing,
                                           pair: { showingPairing = true }, forget: { showingForget = true }, open: store.openVita)
                        }
                    }
                    .padding(.horizontal, 20)
                    .padding(.top, -54)
                    .padding(.bottom, 24)
                }
            }
            .scrollIndicators(.hidden)
            .accessibilityIdentifier("vitadrop.home")
            .ignoresSafeArea(edges: .top)
            .safeAreaInset(edge: .bottom) { tabBar }
            .background(Vita.back.ignoresSafeArea())
            .toolbar(.hidden, for: .navigationBar)
            .preferredColorScheme(.dark)
            .tint(Vita.aqua)
            // iOS ends local browsing in the background; look again on return.
            .onChange(of: scenePhase) { old, new in if new == .active, old != .active { store.returnedToForeground() } }
            .sensoryFeedback(.success, trigger: store.record?.complete == true)
            // A locked iPhone suspends the app and cuts the transfer.
            .onChange(of: store.working, initial: true) { _, working in UIApplication.shared.isIdleTimerDisabled = working }
            .fileImporter(isPresented: $showingImporter, allowedContentTypes: [.data, .item]) { result in
                switch result { case .success(let url): store.select(url); case .failure(let error): store.message = error.localizedDescription }
            }
            .sheet(isPresented: $showingReceived) {
                if let device = store.device, let record = store.record {
                    let name = String(record.remotePath.split(separator: "/").last ?? Substring(record.name))
                    RemoteFileActions(device: device, source: record.remotePath,
                                      entry: RemoteEntry(nameHex: name.utf8.hexString, directory: false, size: record.size, writable: true),
                                      refresh: {}, onMoved: store.updateLocation)
                }
            }
            .sheet(isPresented: $showingLocate) {
                if let device = store.device, let record = store.record {
                    LocateView(device: device, record: record, onSelect: store.updateLocation)
                }
            }
            .sheet(isPresented: $showingExplorer) {
                if let device = store.device { DestinationPicker(device: device, management: true) { _ in } }
            }
            .sheet(isPresented: $showingBatch) {
                if let device = store.device, let queue = store.queue { BatchView(device: device, model: queue) }
            }
            .sheet(isPresented: $showingDestination) {
                if let device = store.device {
                    DestinationPicker(device: device, onSelect: store.selectDestination)
                }
            }
            .sheet(isPresented: $showingPairing) { PairingSheet { raw in showingPairing = false; store.pair(raw) } }
            .confirmationDialog(store.record?.complete == true ? "Enviar outro arquivo?" : "Descartar arquivo?",
                                isPresented: $showingDiscard, titleVisibility: .visible) {
                Button(store.record?.complete == true ? "Liberar espaço no iPhone" : "Descartar", role: .destructive) { store.discard() }
            } message: { Text(store.record?.complete == true ? "A cópia recebida no Vita será preservada e continua no histórico." : "O arquivo parcial no Vita e a cópia de transferência neste iPhone serão descartados.") }
            .confirmationDialog("Esquecer Vita?", isPresented: $showingForget, titleVisibility: .visible) {
                Button("Esquecer Vita", role: .destructive) { store.forget() }
            } message: { Text("Você poderá pareá-lo novamente pelo QR Code.") }
        }
    }

    // MARK: - Transfer card

    @ViewBuilder private var transferCard: some View {
        if let record = store.record {
            VitaCard {
                VStack(spacing: 6) {
                    Image(systemName: record.complete ? "checkmark.seal.fill" : "doc.fill")
                        .font(.system(size: 30, weight: .semibold))
                        .foregroundStyle(record.complete ? Vita.aqua : Vita.ink.opacity(0.85))
                        .symbolEffect(.bounce, value: record.complete)
                        .shadow(color: record.complete ? Vita.aqua.opacity(0.6) : .clear, radius: 10)
                    Text(record.name)
                        .font(.title2.weight(.heavy)).foregroundStyle(Vita.ink)
                        .multilineTextAlignment(.center).lineLimit(3).textSelection(.enabled)
                    Text(record.size.formatted(.byteCount(style: .file)))
                        .font(.subheadline).foregroundStyle(Vita.muted)
                }
                .frame(maxWidth: .infinity)

                if record.complete { delivered(record) }
                else if store.isBusy || store.progress > 0 { progress(record) }
                if !record.complete && !store.isBusy { ready(record) }
                if store.isBusy && !record.complete && !verifying {
                    Button("Pausar", systemImage: "pause.fill", action: store.pause)
                        .buttonStyle(VitaSecondaryButtonStyle())
                }
                Button(record.complete ? "Enviar outro arquivo" : "Descartar transferência",
                       systemImage: record.complete ? "plus" : "trash",
                       role: record.complete ? nil : .destructive) { showingDiscard = true }
                    .font(.footnote.weight(.semibold))
                    .foregroundStyle(record.complete ? Vita.aqua : Vita.warn)
                    .frame(maxWidth: .infinity)
                    .disabled(store.isBusy)
            }
            .animation(.smooth, value: record.complete)
            .animation(.smooth, value: store.isBusy)
        } else {
            VitaCard {
                Button { showingImporter = true } label: {
                    VStack(spacing: 12) {
                        Image(systemName: "square.and.arrow.up.on.square.fill")
                            .font(.system(size: 36, weight: .semibold)).foregroundStyle(Vita.aqua)
                            .shadow(color: Vita.aqua.opacity(0.5), radius: 12)
                        Text("Selecione um arquivo").font(.title2.weight(.heavy)).foregroundStyle(Vita.ink)
                        Text("Pacotes homebrew, saves, músicas ou qualquer arquivo do app Arquivos.")
                            .font(.subheadline).foregroundStyle(Vita.muted).multilineTextAlignment(.center)
                    }
                    .padding(.vertical, 26).frame(maxWidth: .infinity)
                    .background(RoundedRectangle(cornerRadius: 20, style: .continuous)
                        .strokeBorder(Vita.aqua.opacity(0.35), style: StrokeStyle(lineWidth: 1.5, dash: [7, 6])))
                    .contentShape(Rectangle())
                }
                .buttonStyle(.plain)
                .accessibilityLabel("Adicionar arquivo")
                .disabled(store.isBusy)
                Button("Vários arquivos ou pastas", systemImage: "square.stack.3d.up.fill") { showingBatch = true }
                    .buttonStyle(VitaSecondaryButtonStyle())
                    .disabled(store.device == nil || store.isBusy)
            }
        }
    }

    private func progress(_ record: TransferRecord) -> some View {
        VStack(spacing: 10) {
            HStack(alignment: .firstTextBaseline) {
                Text(verifying ? "Verificando" : store.isBusy ? "Enviando" : "Pausado")
                    .font(.headline).foregroundStyle(Vita.ink)
                Spacer()
                if verifying { ProgressView().controlSize(.small) }
                else {
                    // Animate whole percents only: continuous byte updates restarted the
                    // digit transition every frame and left the number unreadable.
                    let percent = Int((fraction * 100).rounded(.down))
                    Text("\(percent)%")
                        .font(.system(size: 30, weight: .heavy, design: .rounded).monospacedDigit())
                        .foregroundStyle(Vita.aqua)
                        .contentTransition(.numericText(value: Double(percent)))
                        .animation(.snappy, value: percent)
                }
            }
            VitaProgressBar(value: fraction)
            HStack {
                Text("\(store.progress.formatted(.byteCount(style: .file))) de \(record.size.formatted(.byteCount(style: .file)))")
                Spacer()
                if verifying { Text("SHA-256 no Vita") }
                else if store.isBusy && store.bytesPerSecond > 0 && store.progress < record.size {
                    Text(Duration.seconds(Double(record.size - store.progress) / store.bytesPerSecond)
                        .formatted(.units(allowed: [.hours, .minutes, .seconds], width: .abbreviated, maximumUnitCount: 2)) + " restantes")
                }
            }
            .font(.footnote.monospacedDigit()).foregroundStyle(Vita.muted)
            if store.isBusy && store.bytesPerSecond > 0 && !verifying {
                Label(UInt64(store.bytesPerSecond).formatted(.byteCount(style: .file)) + "/s", systemImage: "wifi")
                    .font(.caption.monospacedDigit().weight(.semibold)).foregroundStyle(Vita.muted)
                    .frame(maxWidth: .infinity, alignment: .leading)
            }
        }
    }

    private func ready(_ record: TransferRecord) -> some View {
        VStack(spacing: 14) {
            Button { showingDestination = true } label: {
                HStack(spacing: 12) {
                    Image(systemName: "folder.fill").foregroundStyle(Vita.aqua)
                        .frame(width: 38, height: 38).background(Vita.selected, in: RoundedRectangle(cornerRadius: 11))
                    VStack(alignment: .leading, spacing: 2) {
                        Text("Salvar no Vita em").font(.caption).foregroundStyle(Vita.muted)
                        Text(record.destination ?? "Recebidos · ux0:/data/VitaDrop/received")
                            .font(.subheadline.weight(.semibold)).foregroundStyle(Vita.ink).lineLimit(1).truncationMode(.middle)
                    }
                    Spacer(minLength: 0)
                    if record.receiverFingerprint == nil { Image(systemName: "chevron.right").foregroundStyle(Vita.muted) }
                }
                .padding(12)
                .background(.white.opacity(0.05), in: RoundedRectangle(cornerRadius: 16, style: .continuous))
            }
            .buttonStyle(.plain)
            .disabled(store.device == nil || record.receiverFingerprint != nil)
            if record.queued == true {
                Label("Na fila, esperando o Vita", systemImage: "clock.fill")
                    .font(.subheadline.weight(.semibold)).foregroundStyle(Vita.warn)
            }
            Button(record.queued == true ? "Tentar agora" : store.progress > 0 ? "Retomar envio" : "Enviar ao Vita",
                   systemImage: store.progress > 0 ? "arrow.clockwise" : "paperplane.fill") { store.send() }
                .buttonStyle(VitaPrimaryButtonStyle())
                .disabled(store.device == nil || store.working)
            if record.queued == true {
                Button("Tirar da fila") { store.leaveQueue() }
                    .font(.footnote.weight(.semibold)).foregroundStyle(Vita.muted)
            }
        }
    }

    private func delivered(_ record: TransferRecord) -> some View {
        VStack(spacing: 14) {
            VitaProgressBar(value: 1)
            HStack {
                Text("Verificado").font(.headline).foregroundStyle(Vita.aqua)
                Spacer()
                Text("SHA-256 conferido").font(.footnote).foregroundStyle(Vita.muted)
            }
            HStack(alignment: .top, spacing: 10) {
                Image(systemName: "folder.fill").foregroundStyle(Vita.aqua)
                Text(record.remotePath).font(.footnote.monospaced()).foregroundStyle(Vita.ink.opacity(0.85))
                    .textSelection(.enabled)
                    .frame(maxWidth: .infinity, alignment: .leading)
            }
            .padding(12)
            .background(.white.opacity(0.05), in: RoundedRectangle(cornerRadius: 14, style: .continuous))
            if let device = store.device, InstallButton.offers(record.name) {
                InstallButton(device: device, path: record.remotePath)
                    .font(.headline).frame(maxWidth: .infinity).disabled(store.working)
            }
            HStack(spacing: 10) {
                Button("Mover", systemImage: "folder") { showingReceived = true }
                Button("Localizar", systemImage: "magnifyingglass") { showingLocate = true }
            }
            .buttonStyle(VitaSecondaryButtonStyle())
            .disabled(store.device == nil || store.isBusy)
        }
    }

    // MARK: - Tab bar

    private var tabBar: some View {
        HStack(spacing: 6) {
            TabPill(title: "Enviar", symbol: "paperplane.fill", active: true) {}
            TabPill(title: "Histórico", symbol: "clock.arrow.circlepath", active: false) { showingBatch = true }
            TabPill(title: "Explorar", symbol: "folder", active: false) { showingExplorer = true }
                .disabled(store.working)
        }
        .disabled(store.device == nil || store.isBusy)
        .padding(6)
        .background(.ultraThinMaterial, in: Capsule())
        .overlay(Capsule().stroke(Vita.line))
        .padding(.horizontal, 20)
        .padding(.bottom, 4)
    }
}

private struct TabPill: View {
    let title: String
    let symbol: String
    let active: Bool
    let action: () -> Void
    @Environment(\.isEnabled) private var isEnabled
    var body: some View {
        Button(action: action) {
            Label(title, systemImage: symbol)
                .font(.subheadline.weight(.semibold))
                .foregroundStyle(active ? Vita.aqua : Vita.ink.opacity(isEnabled ? 0.85 : 0.4))
                .frame(maxWidth: .infinity, minHeight: 44)
                .background(active ? Vita.selected : .clear, in: Capsule())
        }
        .buttonStyle(.plain)
        .accessibilityAddTraits(active ? .isSelected : [])
    }
}

// MARK: - Hero

private struct Hero: View {
    let device: PairedDevice?
    var body: some View {
        ZStack(alignment: .bottom) {
            // The overlay keeps the fill-scaled art from widening the scroll content.
            Color.clear
                .frame(height: 330).frame(maxWidth: .infinity)
                .overlay { Image("Landscape").resizable().interpolation(.none).scaledToFill() }
                .clipped()
                .accessibilityHidden(true)
            LinearGradient(stops: [.init(color: Vita.back.opacity(0.55), location: 0),
                                   .init(color: .clear, location: 0.3),
                                   .init(color: .clear, location: 0.55),
                                   .init(color: Vita.back, location: 1)],
                           startPoint: .top, endPoint: .bottom)
            VStack {
                HStack {
                    VitaWordmark()
                    Spacer()
                }
                .padding(.horizontal, 22).padding(.top, 62)
                Spacer()
                VitaChip(text: device == nil ? "Nenhum Vita conectado" : "PS Vita Slim · " + device!.host, online: device != nil)
                    .padding(.bottom, 74)
            }
        }
        .frame(height: 330)
    }
}

private struct StatusLine: View {
    let message: String
    let busy: Bool
    var body: some View {
        HStack(alignment: .top, spacing: 10) {
            if busy { ProgressView().controlSize(.small).padding(.top, 1) }
            else { Image(systemName: "info.circle").foregroundStyle(Vita.muted) }
            Text(message).font(.subheadline).foregroundStyle(Vita.ink.opacity(0.9))
                .frame(maxWidth: .infinity, alignment: .leading)
        }
        .padding(.horizontal, 6)
        .animation(.smooth, value: message)
    }
}

/// Several files on their way, or waiting for the console, seen from home.
private struct QueueCard: View {
    let batch: TransferBatch
    let sending: Bool
    let open: () -> Void
    var body: some View {
        Button(action: open) {
            VitaCard {
                HStack(spacing: 12) {
                    Image(systemName: sending ? "arrow.up.circle.fill" : "clock.fill")
                        .font(.title2).foregroundStyle(sending ? Vita.aqua : Vita.warn)
                    VStack(alignment: .leading, spacing: 3) {
                        Text(sending ? "Enviando a fila" : "Fila esperando o Vita").font(.headline).foregroundStyle(Vita.ink)
                        Text("\(batch.finished) de \(batch.items.count) itens").font(.subheadline.monospacedDigit()).foregroundStyle(Vita.muted)
                    }
                    Spacer(minLength: 0)
                    Image(systemName: "chevron.right").foregroundStyle(Vita.muted)
                }
                if sending { VitaProgressBar(value: Double(batch.confirmed) / Double(max(1, batch.size))) }
            }
        }
        .buttonStyle(.plain)
    }
}

private struct ConnectionCard: View {
    let device: PairedDevice?
    let nearby: Bool
    let busy: Bool
    var ringing = false
    let pair: () -> Void
    let forget: () -> Void
    var open: () -> Void = {}
    var body: some View {
        VitaCard {
            HStack(spacing: 14) {
                Image(systemName: "gamecontroller.fill")
                    .font(.system(size: 24)).foregroundStyle(Vita.aqua)
                    .frame(width: 52, height: 48).background(Vita.selected, in: RoundedRectangle(cornerRadius: 15))
                VStack(alignment: .leading, spacing: 3) {
                    Text(device == nil ? "Conectar PS Vita" : "PS Vita pareado").font(.headline).foregroundStyle(Vita.ink)
                    Text(device.map { "\($0.host):\(String($0.port))" } ?? "Abra o VitaDrop no console")
                        .font(.subheadline.monospacedDigit()).foregroundStyle(Vita.muted)
                    if device != nil {
                        Label(nearby ? "Encontrado na rede" : "Procurando na rede…",
                              systemImage: nearby ? "dot.radiowaves.left.and.right" : "magnifyingglass")
                            .font(.caption.weight(.semibold))
                            .foregroundStyle(nearby ? Vita.aqua : Vita.muted)
                            .accessibilityIdentifier("vitadrop.nearby")
                    }
                }
                Spacer(minLength: 0)
                if device != nil { Image(systemName: "checkmark.circle.fill").foregroundStyle(Vita.aqua).accessibilityLabel("Pareado") }
            }
            if device == nil {
                Button("Escanear QR Code", systemImage: "qrcode.viewfinder", action: pair)
                    .buttonStyle(VitaPrimaryButtonStyle()).disabled(busy)
            } else {
                if !nearby {
                    Button(ringing ? "Chamando…" : "Abrir o VitaDrop no Vita", systemImage: "bell.fill", action: open)
                        .buttonStyle(.bordered).font(.subheadline.weight(.semibold))
                        .disabled(busy || ringing)
                        .accessibilityIdentifier("vitadrop.open")
                }
                HStack {
                    Button("Reconectar por QR", systemImage: "qrcode.viewfinder", action: pair)
                    Spacer()
                    Button("Esquecer Vita", action: forget).foregroundStyle(Vita.muted)
                }
                .font(.footnote.weight(.semibold))
                .disabled(busy)
            }
        }
    }
}

private struct PairingSheet: View {
    let onPair: (String) -> Void
    @Environment(\.dismiss) private var dismiss
    @State private var enteredCode = ""
    var body: some View {
        NavigationStack {
            ScrollView {
                VStack(alignment: .leading, spacing: 18) {
                    Text("Aponte a câmera para o QR Code do Vita.").font(.headline)
                    Text("Permita o acesso à Rede Local caso o iOS solicite.").font(.subheadline).foregroundStyle(.secondary)
                    if DataScannerViewController.isSupported && DataScannerViewController.isAvailable {
                        QRScanner { scanned in onPair(scanned) }
                            .frame(height: 300).clipShape(RoundedRectangle(cornerRadius: 18))
                    } else {
                        ContentUnavailableView("Câmera indisponível", systemImage: "qrcode.viewfinder", description: Text("Cole o código de pareamento abaixo."))
                    }
                    Text("Código de pareamento").font(.subheadline.weight(.semibold))
                    TextField("vitadrop://pair…", text: $enteredCode, axis: .vertical)
                        .textFieldStyle(.roundedBorder).textInputAutocapitalization(.never).autocorrectionDisabled().lineLimit(3...6)
                    Button("Conectar") { onPair(enteredCode) }.buttonStyle(.borderedProminent).disabled(enteredCode.isEmpty)
                }.padding(20)
            }
            .navigationTitle("Parear Vita").navigationBarTitleDisplayMode(.inline)
            .vitaSurface()
            .toolbar { ToolbarItem(placement: .cancellationAction) { Button("Cancelar") { dismiss() } } }
        }
    }
}

