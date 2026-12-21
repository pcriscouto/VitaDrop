import SwiftUI

/// What was deleted from the iPhone, still on the Vita for seven days.
struct TrashView: View {
    let device: PairedDevice
    let changed: () -> Void
    @Environment(\.dismiss) private var dismiss
    @State private var items: [TrashItem] = []
    @State private var busy = true
    @State private var error: String?
    @State private var emptying = false

    var body: some View {
        NavigationStack {
            List {
                if let error { Text(error).foregroundStyle(Vita.warn) }
                Section {
                    ForEach(items) { item in
                        HStack(spacing: 12) {
                            Image(systemName: item.directory ? "folder.fill" : "doc.fill").foregroundStyle(Vita.muted)
                            VStack(alignment: .leading, spacing: 3) {
                                Text(item.name).foregroundStyle(Vita.ink).lineLimit(2)
                                Text(item.path).font(.caption2).foregroundStyle(.secondary).lineLimit(1).truncationMode(.middle)
                                Text(item.remaining).font(.caption).foregroundStyle(item.days <= 1 ? Vita.warn : Vita.muted)
                            }
                            Spacer(minLength: 0)
                            Button("Restaurar") { run { try await $0.restoreTrashed(item.id) } }.buttonStyle(.bordered)
                        }
                        .swipeActions {
                            Button("Apagar de vez", role: .destructive) { run { try await $0.removeTrashed(item.id) } }
                        }
                    }
                } footer: {
                    if !items.isEmpty { Text("Itens na lixeira ainda ocupam espaço no cartão. Deslize para apagar um de vez.") }
                }
                .disabled(busy)
                if busy { ProgressView("Consultando o Vita…") }
            }
            .overlay {
                if items.isEmpty && !busy && error == nil {
                    ContentUnavailableView("Lixeira vazia", systemImage: "trash", description: Text("O que você excluir pelo iPhone fica aqui por 7 dias."))
                }
            }
            .navigationTitle("Lixeira do Vita")
            .navigationBarTitleDisplayMode(.inline)
            .vitaSurface()
            .toolbar {
                ToolbarItem(placement: .cancellationAction) { Button("Fechar") { dismiss() } }
                ToolbarItem(placement: .destructiveAction) {
                    Button("Esvaziar", role: .destructive) { emptying = true }.disabled(busy || items.isEmpty)
                }
            }
            .confirmationDialog("Esvaziar a lixeira?", isPresented: $emptying, titleVisibility: .visible) {
                Button("Apagar tudo de vez", role: .destructive) { run { try await $0.emptyTrash() } }
            } message: { Text("Os itens serão apagados do Vita e não poderão ser recuperados.") }
            .task { await load() }
        }
    }

    private func run(_ work: @escaping (TransferClient) async throws -> Void) {
        busy = true
        error = nil
        Task {
            var failure: String?
            do {
                try await work(try await TransferClient(device: device).authorizedClient())
                changed()
            } catch TransferError.remote(409) {
                failure = "Já existe um item no lugar original, ou o cartão não está no Vita."
            } catch { failure = error.localizedDescription }
            await load()
            if let failure { error = failure }
        }
    }

    private func load() async {
        busy = true
        defer { busy = false }
        do {
            items = try await TransferClient(device: device).authorizedClient().trash()
            error = nil
        } catch TransferError.remote(404) {
            error = "Atualize o VitaDrop no Vita para usar a lixeira."
        } catch { self.error = error.localizedDescription }
    }
}
