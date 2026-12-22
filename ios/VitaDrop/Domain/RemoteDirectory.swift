import Foundation

struct RemoteEntry: Decodable, Identifiable, Sendable {
    let nameHex: String
    let directory: Bool
    let size: UInt64
    let writable: Bool
    var id: String { nameHex }
    var name: String { String(hexUTF8: nameHex) ?? "Nome inválido" }
}

extension String {
    init?(hexUTF8 hex: String) {
        let chars = Array(hex)
        guard chars.count.isMultiple(of: 2) else { return nil }
        var bytes: [UInt8] = []
        for index in stride(from: 0, to: chars.count, by: 2) {
            guard let byte = UInt8(String(chars[index...index + 1]), radix: 16) else { return nil }
            bytes.append(byte)
        }
        self.init(bytes: bytes, encoding: .utf8)
    }
}

struct TrashItem: Decodable, Identifiable, Sendable {
    let id: String
    let pathHex: String
    let directory: Bool
    let size: UInt64
    let days: Int
    var path: String { String(hexUTF8: pathHex) ?? "Caminho inválido" }
    var name: String { path.split(separator: "/").last.map(String.init) ?? path }
    var remaining: String {
        let left = days <= 0 ? "Sai na próxima limpeza" : days == 1 ? "Mais 1 dia" : "Mais \(days) dias"
        return directory ? left : left + " · " + size.formatted(.byteCount(style: .file))
    }
}

struct InstalledApp: Decodable, Equatable, Sendable {
    let title: String
    let titleID: String
    let replaced: Bool
    enum CodingKeys: String, CodingKey { case title, replaced, titleID = "title_id" }
}

struct InstallRefusal: Decodable, Equatable, Sendable {
    let error: String
    let code: String
    var message: String {
        switch error {
        case "vpk_damaged": "O VPK está danificado. Baixe-o e envie de novo."
        case "vpk_unsupported": "Este VPK usa um formato que o VitaDrop não aceita."
        case "vpk_unsafe": "O VPK tenta gravar fora da pasta dele e foi recusado por segurança."
        case "vpk_not_app": "Este arquivo não é um app do Vita."
        case "vpk_protected": "Este VPK usa o código de um jogo, do sistema ou do próprio VitaDrop. Instale-o pelo VitaShell, se confiar nele."
        case "vpk_space": "Falta espaço no cartão do Vita."
        case "vpk_refused": "O Vita recusou a instalação (código \(code))."
        default: "O Vita não conseguiu ler ou gravar o app no cartão."
        }
    }
}

struct TrashPage: Decodable, Sendable {
    let entries: [TrashItem]
    let next: Int
    let more: Bool
}

struct DirectoryPage: Decodable, Sendable {
    let entries: [RemoteEntry]
    let next: Int
    let more: Bool
}

struct RemoteFileInfo: Decodable, Sendable {
    let size: UInt64
    let sha256: String
}
