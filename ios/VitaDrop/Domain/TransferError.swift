import Foundation

enum TransferError: LocalizedError {
    case invalidPairing, invalidName, fileTooLarge, fileChanged, invalidReply, keychain, differentDevice, insufficientLocalSpace
    case remote(Int)
    case denied(String)
    case invalidHTTPReply(String)
    /// The Vita is off, asleep or on another network: worth waiting for.
    static func isUnreachable(_ error: Error) -> Bool {
        guard let code = (error as? URLError)?.code else { return false }
        return [.notConnectedToInternet, .networkConnectionLost, .cannotConnectToHost, .cannotFindHost,
                .timedOut, .secureConnectionFailed].contains(code)
    }
    var errorDescription: String? {
        switch self {
        case .invalidPairing: return "Código de pareamento inválido. Escaneie o QR exibido pelo Vita."
        case .invalidName: return "O nome do arquivo contém caracteres incompatíveis."
        case .fileTooLarge: return "O arquivo excede o limite de 4 GiB deste protótipo."
        case .insufficientLocalSpace: return "Espaço insuficiente no iPhone para preparar o arquivo."
        case .fileChanged: return "O arquivo local mudou ou está indisponível."
        case .invalidReply: return "O Vita respondeu com dados inesperados."
        case .invalidHTTPReply(let info): return "Resposta inesperada do Vita. \(info)"
        case .keychain: return "Não foi possível salvar o pareamento com segurança."
        case .differentDevice: return "Esta transferência pertence a outro Vita."
        case .denied(let reason):
            switch reason {
            case "session_required": return "O acesso deste iPhone foi revogado no Vita. Abra o VitaDrop no Vita e autorize com X."
            case "confirmation_unavailable": return "O acesso foi revogado. Abra o VitaDrop no Vita para autorizar este iPhone com X."
            case "pair_in_app": return "Para parear, abra o VitaDrop no Vita e escaneie o QR Code exibido."
            case "pairing_required": return "O Vita não reconhece este pareamento. Reconecte por QR."
            case "pairing_code_invalid": return "O código do Vita expirou. Gere outro QR e tente novamente."
            case "confirmation_expired": return "O prazo para confirmar no Vita expirou. Tente novamente e pressione X."
            case "confirmation_rejected": return "O pedido foi recusado no Vita. Tente novamente se desejar."
            default: return "Acesso recusado. Confirme no Vita ou refaça o pareamento."
            }
        case .remote(let code):
            switch code {
            case 403: return "Acesso recusado. Confirme no Vita ou refaça o pareamento."
            case 404: return "Transferência indisponível no Vita."
            case 409: return "Estado da transferência incompatível. Tente retomar."
            case 413: return "O bloco enviado excedeu o limite permitido."
            case 422: return "O Vita detectou um arquivo corrompido. Descarte o parcial e tente novamente."
            case 507: return "Espaço insuficiente no Vita. Se houver itens na lixeira, esvazie-a em Explorar."
            default: return "Falha do Vita (HTTP \(code)). Tente retomar."
            }
        }
    }
}

