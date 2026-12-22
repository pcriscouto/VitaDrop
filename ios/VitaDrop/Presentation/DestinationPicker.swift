import SwiftUI

struct DestinationPicker: View {
    let device: PairedDevice
    var management = false
    let onSelect: (String) -> Void
    @Environment(\.dismiss) private var dismiss
    @State private var current = "ux0:/data"
    @State private var writable = true
    @State private var entries: [RemoteEntry] = []
    @State private var client: TransferClient?
    @State private var busy = false
    @State private var error: String?
    @State private var creating = false
    @State private var showingTrash = false
    @State private var folderName = ""
    @State private var selectedFile: RemoteEntry?
    @State private var next = 0
    @State private var more = false
    @State private var favorites: [String] = []
    @State private var suggestions: [Suggestion] = []
    private struct Suggestion: Identifiable {
        let title: String
        let path: String
        var id: String { path }
    }
    private var favoriteKey: String { "vitadrop.favorites." + device.fingerprint }

    var body: some View {
        NavigationStack {
            List {
                if !suggestions.isEmpty {
                    Section("Sugestões no seu Vita") {
                        ForEach(suggestions) { suggestion in
                            Button { navigate(suggestion.path, writable: true) } label: {
                                VStack(alignment: .leading, spacing: 3) {
                                    Label(suggestion.title, systemImage: "folder.fill")
                                    Text(suggestion.path).font(.caption).foregroundStyle(.secondary)
                                }
                            }
                        }
                    }
                }
                Section("Favoritos") {
                    ForEach(favorites, id: \.self) { path in
                        Button { navigate(path) } label: { Label(path, systemImage: "star.fill") }
                    }
                    if current.contains("/") {
                        Button(favorites.contains(current) ? "Remover favorito" : "Favoritar esta pasta",
                               systemImage: favorites.contains(current) ? "star.slash" : "star") {
                            if favorites.contains(current) { favorites.removeAll { $0 == current } }
                            else { favorites.append(current) }
                            UserDefaults.standard.set(favorites, forKey: favoriteKey)
                        }
                    }
                }
                Section("Armazenamento") {
                    ForEach(["ux0:", "uma0:", "ur0:"], id: \.self) { volume in
                        Button {
                            navigate(volume, writable: false)
                        } label: {
                            Label(volume, systemImage: "externaldrive")
                        }
                    }
                }
                Section {
                    if current.contains("/") {
                        Button("Voltar", systemImage: "arrow.up") {
                            navigate(String(current[..<current.lastIndex(of: "/")!]))
                        }
                    }
                    if busy { ProgressView("Conectando ao Vita…") }
                    if let error { Text(error).foregroundStyle(.secondary) }
                    ForEach(entries) { entry in
                        if entry.directory {
                            Button {
                                navigate(current + "/" + entry.name, writable: entry.writable)
                            } label: {
                                Label(entry.name, systemImage: "folder.fill")
                            }
                            .contextMenu {
                                if management {
                                    Button("Gerenciar pasta", systemImage: "ellipsis.circle") { selectedFile = entry }
                                }
                            }
                        } else if management {
                            Button { selectedFile = entry } label: { Label(entry.name, systemImage: "doc") }
                        } else {
                            Label(entry.name, systemImage: "doc").foregroundStyle(.secondary)
                        }
                    }
                    if more {
                        Button("Carregar mais") { Task { await load(append: true) } }
                    }
                } header: {
                    Text(current).textCase(nil)
                }
            }
            .navigationTitle(management ? "Arquivos do Vita" : "Salvar no Vita")
            .vitaSurface()
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) { Button("Cancelar") { dismiss() } }
                if management {
                    ToolbarItem(placement: .primaryAction) {
                        Button("Lixeira", systemImage: "trash") { showingTrash = true }
                    }
                }
                ToolbarItem(placement: .primaryAction) {
                    Button("Nova pasta", systemImage: "folder.badge.plus") {
                        folderName = ""; creating = true
                    }
                    .disabled(busy || !current.contains("/") || !writable || current.hasPrefix("ur0:"))
                }
            }
            .safeAreaInset(edge: .bottom) {
                if !management { Button("Selecionar esta pasta") { onSelect(current); dismiss() }
                    .buttonStyle(VitaPrimaryButtonStyle())
                    .disabled(busy || error != nil || !current.contains("/") || !writable || current.hasPrefix("ur0:"))
                    .padding()
                    .frame(maxWidth: .infinity)
                    .background(.bar) }
            }
            .sheet(isPresented: $showingTrash) { TrashView(device: device) { Task { await load() } } }
            .sheet(item: $selectedFile) { entry in
                RemoteFileActions(device: device, source: current + "/" + entry.name, entry: entry) { Task { await load() } }
            }
            .alert("Nova pasta", isPresented: $creating) {
                TextField("Nome", text: $folderName)
                Button("Criar") {
                    Task {
                        do {
                            guard let client else { return }
                            try await client.makeDirectory(current + "/" + folderName)
                            await load()
                        } catch { self.error = error.localizedDescription }
                    }
                }
                Button("Cancelar", role: .cancel) {}
            }
            .task {
                favorites = UserDefaults.standard.stringArray(forKey: favoriteKey) ?? []
                await load()
                await discoverSuggestions()
            }
        }
    }

    private func discoverSuggestions() async {
        guard let client else { return }
        let candidates = [
            Suggestion(title: "Recebidos", path: "ux0:/data/VitaDrop/received"),
            Suggestion(title: "Jogos PSP", path: "ux0:/pspemu/ISO"),
            Suggestion(title: "Jogos e homebrew PSP", path: "ux0:/pspemu/PSP/GAME"),
            Suggestion(title: "Conteúdo do RetroArch", path: "ux0:/data/retroarch/roms"),
            Suggestion(title: "Dados do cartão", path: "uma0:/data")
        ]
        for candidate in candidates {
            if Task.isCancelled { return }
            if (try? await client.directories(candidate.path)) != nil { suggestions.append(candidate) }
        }
    }

    private func navigate(_ path: String, writable: Bool? = nil) {
        current = path
        self.writable = writable ?? (path.hasPrefix("ux0:/data") || path.hasPrefix("uma0:/data"))
        Task { await load() }
    }

    @MainActor private func load(append: Bool = false) async {
        busy = true
        error = nil
        let path = current
        if !append { entries = []; next = 0; more = false }
        defer { if current == path { busy = false } }
        do {
            let connected: TransferClient
            if let client { connected = client }
            else {
                connected = try await TransferClient(device: device).authorizedClient()
                client = connected
            }
            let page = try await connected.directories(path, offset: append ? next : 0)
            guard path == current else { return }
            entries += page.entries
            next = page.next
            more = page.more
        } catch {
            guard path == current else { return }
            self.error = error.localizedDescription
        }
    }
}
