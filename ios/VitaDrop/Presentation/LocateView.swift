import SwiftUI

struct LocateView: View {
    let device: PairedDevice
    let record: TransferRecord
    let onSelect: (String) -> Void
    @Environment(\.dismiss) private var dismiss
    @State private var paths: [String] = []
    @State private var busy = true
    @State private var message = "Procurando o arquivo pelo conteúdo…"

    var body: some View {
        NavigationStack {
            List {
                Section("Última localização conhecida") {
                    Text(record.remotePath)
                    Text(record.size.formatted(.byteCount(style: .file))).font(.caption)
                }
                Section("Resultados") {
                    if busy { ProgressView(message) }
                    else if paths.isEmpty { Text(message).foregroundStyle(.secondary) }
                    ForEach(paths, id: \.self) { path in
                        Button(path, systemImage: "doc") { onSelect(path); dismiss() }
                    }
                }
            }
            .navigationTitle("Localizar arquivo")
            .vitaSurface()
            .toolbar { ToolbarItem(placement: .cancellationAction) { Button("Fechar") { dismiss() } } }
            .task {
                defer { busy = false }
                do {
                    let client = try await TransferClient(device: device).authorizedClient()
                    paths = try await client.locate(record)
                    if paths.count == 1 { onSelect(paths[0]); dismiss() }
                    else if paths.isEmpty { message = "Nenhum arquivo correspondente encontrado nas pastas consultadas." }
                } catch { message = error.localizedDescription }
            }
        }
    }
}
