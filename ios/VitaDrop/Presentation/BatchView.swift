import SwiftUI
import UniformTypeIdentifiers

struct BatchView: View {
    let device: PairedDevice
    @Bindable var model: BatchViewModel
    @State private var picker = false
    @State private var files = false
    @State private var applyToAll = false
    @State private var locating: LocateItem?
    @State private var managing: LocateItem?
    private struct LocateItem: Identifiable {
        let batch: String
        let id: String
        let record: TransferRecord
    }
    @Environment(\.dismiss) private var dismiss

    var body: some View {
        NavigationStack {
            List {
                Section {
                    Button(model.destination, systemImage: "folder") { picker = true }.disabled(model.busy)
                    Button("Adicionar arquivos ou pastas", systemImage: "plus") { files = true }.disabled(model.busy)
                } header: {
                    Text("Novo envio").textCase(nil)
                } footer: {
                    Text("Pastas mantêm a estrutura de subpastas no Vita. Arquivos idênticos no destino são pulados.")
                }
                .listRowBackground(Vita.panel)
                ForEach(model.batches) { batch in
                    Section {
                        BatchSummary(batch: batch, busy: model.busy,
                                     pause: { model.pause() }, send: { model.send(batch.id) },
                                     leave: { model.leaveQueue(batch.id) })
                        ForEach(batch.items) { item in
                            VStack(alignment: .leading, spacing: 6) {
                                HStack(alignment: .top, spacing: 10) {
                                    Image(systemName: item.record == nil ? "folder.fill" : item.state.symbol)
                                        .foregroundStyle(item.record == nil ? Vita.muted : item.state.color)
                                        .symbolEffect(.pulse, isActive: item.state == .sending)
                                        .frame(width: 22)
                                    VStack(alignment: .leading, spacing: 3) {
                                        Text(item.relativePath).foregroundStyle(Vita.ink).lineLimit(2)
                                        HStack {
                                            Text(item.state.label)
                                            if let size = item.record?.size { Spacer(); Text(size.formatted(.byteCount(style: .file))) }
                                        }
                                        .font(.caption).foregroundStyle(item.state.color)
                                        if item.state == .sending, let size = item.record?.size, size > 0 {
                                            VitaProgressBar(value: Double(item.confirmed) / Double(size)).padding(.top, 2)
                                        }
                                    }
                                }
                                if let error = item.error { Text(error).font(.caption).foregroundStyle(Vita.warn) }
                                if item.state == .verified || item.state == .identical, let record = item.record {
                                    Text(record.remotePath).font(.caption2).foregroundStyle(.secondary)
                                    if InstallButton.offers(record.name) {
                                        InstallButton(device: device, path: record.remotePath).disabled(model.busy)
                                    }
                                    HStack {
                                        Button("Localizar", systemImage: "magnifyingglass") {
                                            locating = LocateItem(batch: batch.id, id: item.id, record: record)
                                        }.buttonStyle(.borderless)
                                        Button("Gerenciar", systemImage: "folder") {
                                            managing = LocateItem(batch: batch.id, id: item.id, record: record)
                                        }.buttonStyle(.borderless)
                                    }.disabled(model.busy)
                                }
                                if item.state == .pending {
                                    Toggle("Aplicar aos conflitos do lote", isOn: $applyToAll)
                                    Menu("Resolver conflito") {
                                        if item.existingHash != nil {
                                            Button("Substituir", role: .destructive) { model.resolve(batch.id, item.id, .replace, all: applyToAll) }
                                        }
                                        Button("Manter ambos") { model.resolve(batch.id, item.id, .keepBoth, all: applyToAll) }
                                        Button("Pular") { model.resolve(batch.id, item.id, .skip, all: applyToAll) }
                                    }.disabled(model.busy)
                                }
                            }
                        }
                    } header: {
                        Label(batch.destination, systemImage: "folder").textCase(nil).lineLimit(1).truncationMode(.middle)
                    }
                    .listRowBackground(Vita.panel)
                }
                if !model.message.isEmpty { Text(model.message).font(.footnote) }
            }
            .navigationTitle("Fila de transferências")
            .vitaSurface()
            .toolbar { ToolbarItem(placement: .cancellationAction) { Button("Fechar") { dismiss() } } }
            .sheet(item: $managing) { item in
                let name = String(item.record.remotePath.split(separator: "/").last ?? Substring(item.record.name))
                RemoteFileActions(device: device, source: item.record.remotePath,
                                  entry: RemoteEntry(nameHex: name.utf8.hexString, directory: false, size: item.record.size, writable: true),
                                  refresh: {}, onMoved: { path in
                                      model.updateLocation(batchID: item.batch, itemID: item.id, path: path)
                                  })
            }
            .sheet(item: $locating) { item in
                LocateView(device: device, record: item.record) { path in
                    model.updateLocation(batchID: item.batch, itemID: item.id, path: path)
                }
            }
            .sheet(isPresented: $picker) { DestinationPicker(device: device) { model.destination = $0 } }
            .fileImporter(isPresented: $files, allowedContentTypes: [.item, .folder], allowsMultipleSelection: true) {
                switch $0 { case .success(let urls): model.add(urls); case .failure(let error): model.message = error.localizedDescription }
            }
            .task { await model.load() }
        }
    }
}

/// "97 enviados · 3 pendentes": the batch is only complete once every conflict is resolved.
private struct BatchSummary: View {
    let batch: TransferBatch
    let busy: Bool
    let pause: () -> Void
    let send: () -> Void
    let leave: () -> Void
    private var complete: Bool { batch.pending == 0 && batch.finished == batch.items.count }
    var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            HStack(alignment: .firstTextBaseline) {
                Text(complete ? "Concluído" : batch.queued == true && !busy ? "Esperando o Vita" : batch.pending > 0 ? "Aguardando decisões" : "Em andamento")
                    .font(.headline).foregroundStyle(complete ? Vita.aqua : batch.pending > 0 ? Vita.warn : Vita.ink)
                Spacer()
                Text(Double(batch.confirmed) / Double(max(1, batch.size)), format: .percent.precision(.fractionLength(0)))
                    .font(.title3.weight(.heavy).monospacedDigit()).foregroundStyle(Vita.aqua)
            }
            VitaProgressBar(value: complete ? 1 : Double(batch.confirmed) / Double(max(1, batch.size)))
            HStack(spacing: 6) {
                Text("\(batch.items.filter { $0.state == .verified }.count) enviados")
                let identical = batch.items.filter { $0.state == .identical }.count
                if identical > 0 { Text("· \(identical) idênticos") }
                if batch.pending > 0 { Text("· \(batch.pending) pendentes").foregroundStyle(Vita.warn) }
                let failed = batch.items.filter { $0.state == .failed }.count
                if failed > 0 { Text("· \(failed) com falha").foregroundStyle(Vita.warn) }
            }
            .font(.footnote.weight(.medium)).foregroundStyle(Vita.muted)
            if busy {
                Button("Pausar", systemImage: "pause.fill", action: pause).buttonStyle(VitaSecondaryButtonStyle())
            } else if !complete {
                Button(batch.queued == true ? "Tentar agora" : "Enviar / retomar", systemImage: "paperplane.fill", action: send).buttonStyle(VitaPrimaryButtonStyle())
                if batch.queued == true {
                    Button("Tirar da fila", action: leave).font(.footnote.weight(.semibold)).buttonStyle(.borderless).frame(maxWidth: .infinity)
                }
            }
        }
        .padding(.vertical, 6)
    }
}

extension QueueState {
    var symbol: String {
        switch self {
        case .waiting: "clock"
        case .sending: "arrow.up.circle.fill"
        case .verified: "checkmark.seal.fill"
        case .identical: "equal.circle.fill"
        case .pending: "exclamationmark.circle.fill"
        case .skipped: "arrow.uturn.right.circle"
        case .failed: "xmark.octagon.fill"
        }
    }
    var color: Color {
        switch self {
        case .verified, .identical, .sending: Vita.aqua
        case .pending, .failed: Vita.warn
        case .waiting, .skipped: Vita.muted
        }
    }
}
