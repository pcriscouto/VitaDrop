import SwiftUI

struct RemoteFileActions: View {
    let device: PairedDevice
    let source: String
    let entry: RemoteEntry
    let refresh: () -> Void
    var onMoved: ((String) -> Void)? = nil
    @Environment(\.dismiss) private var dismiss
    @State private var confirmation = false
    @State private var rename = false
    @State private var name = ""
    @State private var purpose: String?
    @State private var busy = false
    @State private var error: String?
    @State private var exported: URL?
    @State private var retry: Mutation?

    private struct Mutation {
        let id: String
        let operation: String
        let target: String?
        let hash: String
    }

    var body: some View {
        NavigationStack {
            List {
                Section {
                    Label(entry.name, systemImage: "doc.fill").font(.headline)
                    Text(source).font(.caption).foregroundStyle(.secondary)
                    if !entry.directory { Text(entry.size.formatted(.byteCount(style: .file))) }
                }
                if !entry.directory, InstallButton.offers(entry.name) {
                    Section { InstallButton(device: device, path: source) { refresh(); dismiss() } }.disabled(busy)
                }
                Section {
                    if !entry.directory { Button("Baixar para o iPhone", systemImage: "arrow.down.to.line") { download() } }
                    if let exported { ShareLink(item: exported) { Label("Salvar em Arquivos", systemImage: "square.and.arrow.up") } }
                    Button("Copiar", systemImage: "doc.on.doc") { purpose = "copy" }
                    if entry.writable {
                        Button("Mover", systemImage: "folder") { purpose = "move" }
                        Button("Renomear", systemImage: "pencil") { name = entry.name; rename = true }
                        Button("Excluir", systemImage: "trash", role: .destructive) { confirmation = true }
                    }
                }
                .disabled(busy || retry != nil)
                if busy { ProgressView("Processando no Vita…") }
                if let error { Text(error).foregroundStyle(.secondary) }
                if let retry {
                    Button("Consultar / retomar operação") { run(retry.operation, target: retry.target, existing: retry) }.disabled(busy)
                }
            }
            .navigationTitle(entry.directory ? "Pasta" : "Arquivo")
            .vitaSurface()
            .toolbar { ToolbarItem(placement: .cancellationAction) { Button("Fechar") { dismiss() }.disabled(busy) } }
            .sheet(item: Binding(get: { purpose.map { OperationChoice(value: $0) } }, set: { purpose = $0?.value })) { selected in
                DestinationPicker(device: device) { target in
                    purpose = nil
                    run(selected.value, target: target + "/" + entry.name)
                }
            }
            .alert("Renomear arquivo", isPresented: $rename) {
                TextField("Nome", text: $name)
                Button("Salvar") {
                    guard !name.contains("/"), !name.isEmpty, let slash = source.lastIndex(of: "/") else { return }
                    run("move", target: String(source[..<slash]) + "/" + name)
                }
                Button("Cancelar", role: .cancel) {}
            }
            .confirmationDialog(entry.directory ? "Excluir a pasta e todo seu conteúdo?" : "Excluir este arquivo?", isPresented: $confirmation, titleVisibility: .visible) {
                Button("Mover para a lixeira", role: .destructive) { run("delete", target: nil) }
                Button("Cancelar", role: .cancel) {}
            } message: { Text("Fica 7 dias na lixeira do Vita, em Explorar, e pode ser restaurado.\n" + source) }
        }
    }

    private struct OperationChoice: Identifiable {
        let value: String
        var id: String { value }
    }

    private func run(_ operation: String, target: String?, existing: Mutation? = nil) {
        busy = true
        error = nil
        Task {
            defer { busy = false }
            do {
                let client = try await TransferClient(device: device).authorizedClient()
                if operation == "delete" {
                    // The same id on a retry: the Vita trashes the item once.
                    let id = existing?.id ?? UUID().uuidString.replacingOccurrences(of: "-", with: "").lowercased()
                    retry = Mutation(id: id, operation: operation, target: nil, hash: "")
                    do { try await client.moveToTrash(source, id: id) }
                    catch TransferError.remote(404) {
                        retry = nil
                        error = "O item não existe mais, ou o VitaDrop do Vita precisa ser atualizado."
                        return
                    } catch TransferError.denied("Forbidden") {
                        retry = nil
                        error = "Esta pasta é protegida."
                        return
                    }
                    retry = nil
                    refresh()
                    dismiss()
                    return
                }
                if entry.directory {
                    try await RemoteTreeOperation(client: client).execute(operation: operation, source: source, target: target)
                    refresh()
                    dismiss()
                    return
                }
                let mutation: Mutation
                if let existing { mutation = existing }
                else {
                    let info = try await client.fileInfo(source)
                    mutation = Mutation(id: UUID().uuidString.replacingOccurrences(of: "-", with: "").lowercased(),
                                        operation: operation, target: target, hash: info.sha256)
                }
                retry = mutation
                try await client.mutate(mutation.operation, id: mutation.id, source: source,
                                         target: mutation.target, hash: mutation.hash)
                if mutation.operation == "move", let target = mutation.target { onMoved?(target) }
                retry = nil
                refresh()
                dismiss()
            } catch TransferError.remote(409) {
                retry = nil
                error = "O arquivo mudou ou o destino já existe."
            } catch { self.error = error.localizedDescription }
        }
    }

    private func download() {
        busy = true
        error = nil
        Task {
            defer { busy = false }
            do {
                let client = try await TransferClient(device: device).authorizedClient()
                let folder = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
                try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
                let file = folder.appendingPathComponent(entry.name)
                try await client.download(source, to: file)
                exported = file
            } catch { self.error = error.localizedDescription }
        }
    }
}
