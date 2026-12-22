import SwiftUI

/// "Instalar no Vita" for a VPK that is already there. The Vita shows what the
/// app is and asks for X; nothing is installed from here alone.
struct InstallButton: View {
    let device: PairedDevice
    let path: String
    /// Called when the VPK went to the trash after the installation.
    var removed: () -> Void = {}
    @State private var step: Step?
    @State private var installed: InstalledApp?
    @State private var asking = false
    @State private var failure: String?

    private enum Step: String {
        case checking = "Conferindo o VPK no Vita…"
        case opening = "Abrindo o VitaDrop no Vita…"
        case waiting = "Confirme no Vita com X. Depois, espere a instalação."
        case trashing = "Movendo o VPK para a lixeira…"
    }

    static func offers(_ name: String) -> Bool { (name as NSString).pathExtension.lowercased() == "vpk" }

    var body: some View {
        VStack(alignment: .leading, spacing: 8) {
            Button(action: install) {
                HStack(spacing: 8) {
                    if step != nil { ProgressView().controlSize(.small) } else { Image(systemName: "square.and.arrow.down.on.square") }
                    Text(step == nil ? "Instalar no Vita" : "Instalando")
                }
            }
            .buttonStyle(.borderless)
            .disabled(step != nil)
            .accessibilityIdentifier("vitadrop.install")
            if let step { Text(step.rawValue).font(.caption).foregroundStyle(Vita.muted) }
            else if let failure { Text(failure).font(.caption).foregroundStyle(Vita.warn) }
            else if let installed { Text("\(installed.title) instalado no Vita.").font(.caption).foregroundStyle(Vita.aqua) }
        }
        .confirmationDialog(installed.map { "\($0.title) foi instalado" } ?? "", isPresented: $asking, titleVisibility: .visible) {
            Button("Mover o VPK para a lixeira") { discard() }
            Button("Manter o VPK", role: .cancel) {}
        } message: { Text("O app já está no Vita e não precisa mais do arquivo. Ele fica 7 dias na lixeira.") }
    }

    private func install() {
        failure = nil
        installed = nil
        step = .checking
        Task {
            defer { step = nil }
            do {
                do { try await attempt() }
                catch where TransferError.isUnreachable(error) {
                    step = .opening
                    guard await openVita() else { throw error }
                    try await attempt()
                }
                asking = true
            } catch TransferError.remote(404) {
                failure = "O arquivo não está mais nesse lugar, ou o VitaDrop do Vita precisa ser atualizado."
            } catch where TransferError.isUnreachable(error) {
                failure = step == .waiting ? "A conexão caiu. Veja no Vita se a instalação terminou." : "Abra o VitaDrop no Vita e tente de novo."
            } catch { failure = error.localizedDescription }
        }
    }

    private func attempt() async throws {
        step = .checking
        let client = try await TransferClient(device: device).authorizedClient()
        let info = try await client.fileInfo(path)
        step = .waiting
        installed = try await client.install(path, hash: info.sha256)
    }

    private func openVita() async -> Bool {
        guard await VitaDoorbell.ring(host: device.host, token: device.token) == .opening else { return false }
        for _ in 0..<10 {
            try? await Task.sleep(for: .seconds(2))
            if await LocalNetworkProbe.check(host: device.host, port: device.port, seconds: 2).connected { return true }
        }
        return false
    }

    private func discard() {
        step = .trashing
        Task {
            defer { step = nil }
            do {
                let client = try await TransferClient(device: device).authorizedClient()
                try await client.moveToTrash(path, id: UUID().uuidString.replacingOccurrences(of: "-", with: "").lowercased())
                removed()
            } catch { failure = error.localizedDescription }
        }
    }
}
