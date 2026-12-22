import SwiftUI
import UIKit
import UniformTypeIdentifiers

/// "Enviar ao PS Vita" in the share sheet: copies the files to the app's queue.
@objc(ShareViewController)
final class ShareViewController: UIViewController {
    private let model = ShareModel()

    override func viewDidLoad() {
        super.viewDidLoad()
        let providers = (extensionContext?.inputItems as? [NSExtensionItem] ?? []).flatMap { $0.attachments ?? [] }
        let host = UIHostingController(rootView: ShareView(model: model, cancel: { [weak self] in
            self?.model.cancel()
            self?.extensionContext?.cancelRequest(withError: CocoaError(.userCancelled))
        }, done: { [weak self] in
            self?.extensionContext?.completeRequest(returningItems: nil)
        }))
        addChild(host)
        host.view.frame = view.bounds
        host.view.autoresizingMask = [.flexibleWidth, .flexibleHeight]
        view.addSubview(host.view)
        host.didMove(toParent: self)
        model.start(providers)
    }
}

@MainActor @Observable
final class ShareModel {
    enum State: Equatable { case copying(Int, Int), queued(Int, skipped: Int), failed(String) }
    private(set) var state = State.copying(0, 0)
    private var task: Task<Void, Never>?

    func start(_ providers: [NSItemProvider]) {
        state = .copying(0, providers.count)
        task = Task {
            guard let inbox = SharedInbox() else { state = .failed("O VitaDrop não tem acesso à própria fila. Reinstale o app."); return }
            var folder: URL?
            do {
                let target = try inbox.begin()
                folder = target
                var taken = 0, failure: Error?
                for (index, provider) in providers.enumerated() {
                    try Task.checkCancellation()
                    do { try await Self.take(provider, into: target); taken += 1 }
                    catch { failure = error }
                    state = .copying(index + 1, providers.count)
                }
                try Task.checkCancellation()
                guard taken > 0 else { throw failure ?? CocoaError(.fileReadUnknown) }
                try inbox.commit(target)
                state = .queued(taken, skipped: providers.count - taken)
            } catch {
                if let folder { inbox.remove(folder) }
                let full = (error as? CocoaError)?.code == .fileWriteOutOfSpace
                if !Task.isCancelled {
                    state = .failed(full ? "Não há espaço no iPhone para preparar o envio." : "Não foi possível ler o que você compartilhou.")
                }
            }
        }
    }

    func cancel() { task?.cancel() }

    private nonisolated static func take(_ provider: NSItemProvider, into folder: URL) async throws {
        // A file's own type comes first; its address (public.file-url) is not one.
        let type = provider.registeredTypeIdentifiers.first {
            guard let type = UTType($0) else { return false }
            return !type.conforms(to: .url) && (type.conforms(to: .data) || type.conforms(to: .directory))
        }
        guard let type else { throw CocoaError(.fileReadUnsupportedScheme) }
        try await withCheckedThrowingContinuation { (continuation: CheckedContinuation<Void, Error>) in
            // The system deletes its copy when this block returns.
            provider.loadFileRepresentation(forTypeIdentifier: type) { url, error in
                continuation.resume(with: Result {
                    guard let url else { throw error ?? CocoaError(.fileReadUnknown) }
                    try SharedInbox.place(url, named: name(url, provider.suggestedName), in: folder)
                })
            }
        }
    }

    /// The suggested name is the one the person knows, often without extension.
    nonisolated static func name(_ url: URL, _ suggested: String?) -> String {
        guard let suggested, !suggested.isEmpty else { return url.lastPathComponent }
        let ext = url.pathExtension
        return ext.isEmpty || (suggested as NSString).pathExtension.lowercased() == ext.lowercased() ? suggested : suggested + "." + ext
    }
}

private struct ShareView: View {
    let model: ShareModel
    let cancel: () -> Void
    let done: () -> Void

    var body: some View {
        VStack(spacing: 18) {
            Spacer()
            switch model.state {
            case .copying(let ready, let total):
                ProgressView().controlSize(.large)
                Text("Preparando o envio…").font(.title2.bold())
                if total > 1 { Text("\(ready) de \(total)").foregroundStyle(Vita.muted).monospacedDigit() }
            case .queued(let count, let skipped):
                Image(systemName: "checkmark.circle.fill").font(.system(size: 56)).foregroundStyle(Vita.aqua)
                Text(count == 1 ? "Arquivo na fila" : "\(count) arquivos na fila").font(.title2.bold())
                Text("Abra o VitaDrop no iPhone. O envio começa sozinho.")
                    .foregroundStyle(Vita.muted).multilineTextAlignment(.center)
                if skipped > 0 {
                    Text(skipped == 1 ? "1 item não pôde ser lido." : "\(skipped) itens não puderam ser lidos.").foregroundStyle(Vita.warn)
                }
            case .failed(let reason):
                Image(systemName: "exclamationmark.triangle.fill").font(.system(size: 48)).foregroundStyle(Vita.warn)
                Text("Nada foi para a fila").font(.title2.bold())
                Text(reason).foregroundStyle(Vita.muted).multilineTextAlignment(.center)
            }
            Spacer()
            if case .copying = model.state {
                Button("Cancelar", action: cancel).buttonStyle(.bordered).controlSize(.large)
            } else {
                Button(action: done) { Text("Concluir").frame(maxWidth: .infinity) }
                    .buttonStyle(VitaPrimaryButtonStyle()).accessibilityIdentifier("vitadrop.share.done")
            }
        }
        .padding(24)
        .frame(maxWidth: .infinity, maxHeight: .infinity)
        .foregroundStyle(Vita.ink)
        .background(Vita.back.ignoresSafeArea())
        .tint(Vita.aqua)
        .preferredColorScheme(.dark)
    }
}
