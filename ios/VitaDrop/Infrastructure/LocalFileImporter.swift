import Foundation
import CryptoKit

enum LocalFileImporter {
    static func importFile(_ source: URL, into folder: URL) throws -> TransferRecord {
        let access = source.startAccessingSecurityScopedResource()
        defer { if access { source.stopAccessingSecurityScopedResource() } }
        let name = source.lastPathComponent
        guard !name.isEmpty, name.utf8.count <= 120, name != ".", name != "..", !name.hasSuffix("."), !name.hasSuffix(" "),
              !name.unicodeScalars.contains(where: { $0.value < 32 || $0.value == 127 || "/\\:*?\"<>|".unicodeScalars.contains($0) }) else { throw TransferError.invalidName }
        let id = UUID().uuidString.replacingOccurrences(of: "-", with: "").lowercased()
        let localName = id + ".source"
        let destination = folder.appendingPathComponent(localName)
        var coordinationError: NSError?
        var copyResult: Result<UInt64, Error>?
        NSFileCoordinator(filePresenter: nil).coordinate(readingItemAt: source, options: .withoutChanges, error: &coordinationError) { coordinated in
            copyResult = Result {
                let attributes = try FileManager.default.attributesOfItem(atPath: coordinated.path)
                guard attributes[.type] as? FileAttributeType == .typeRegular,
                      let size = (attributes[.size] as? NSNumber)?.uint64Value else { throw TransferError.fileChanged }
                guard size <= TransferClient.fileLimit else { throw TransferError.fileTooLarge }
                let available = try? folder.resourceValues(forKeys: [.volumeAvailableCapacityForImportantUsageKey]).volumeAvailableCapacityForImportantUsage
                if let available, available >= 0, UInt64(available) < size + 1_048_576 { throw TransferError.insufficientLocalSpace }
                try FileManager.default.copyItem(at: coordinated, to: destination)
                return size
            }
        }
        do {
            if let coordinationError { throw coordinationError }
            guard let copyResult else { throw TransferError.fileChanged }
            let size = try copyResult.get()
            let input = try FileHandle(forReadingFrom: destination)
            defer { try? input.close() }
            var sha = SHA256(); var bytes: UInt64 = 0
            while let chunk = try input.read(upToCount: TransferClient.blockSize), !chunk.isEmpty { sha.update(data: chunk); bytes += UInt64(chunk.count) }
            guard bytes == size else { throw TransferError.fileChanged }
            return TransferRecord(id: id, name: name, size: size, sha256: sha.finalize().hexString, localName: localName)
        } catch { try? FileManager.default.removeItem(at: destination); throw error }
    }

}
