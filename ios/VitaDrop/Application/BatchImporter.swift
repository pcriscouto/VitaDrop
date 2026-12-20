import Foundation

enum BatchImporter {
    static func prepare(_ sources: [URL], destination: String, fingerprint: String, staging: URL) throws -> TransferBatch {
        var items: [QueueItem] = []
        do {
            for source in sources {
                let access = source.startAccessingSecurityScopedResource()
                defer { if access { source.stopAccessingSecurityScopedResource() } }
                try append(source, relative: source.lastPathComponent, destination: destination, staging: staging, into: &items)
            }
            return TransferBatch(id: UUID().uuidString, destination: destination, fingerprint: fingerprint, items: items)
        } catch {
            for item in items {
                if let record = item.record {
                    try? FileManager.default.removeItem(at: staging.appendingPathComponent(record.localName))
                }
            }
            throw error
        }
    }

    private static func append(_ url: URL, relative: String, destination: String,
                               staging: URL, into items: inout [QueueItem]) throws {
        let values = try url.resourceValues(forKeys: [.isDirectoryKey, .isSymbolicLinkKey])
        guard values.isSymbolicLink != true, !url.lastPathComponent.hasPrefix(".") else { throw TransferError.invalidName }
        if values.isDirectory == true {
            items.append(QueueItem(id: UUID().uuidString, relativePath: relative, record: nil))
            let children = try FileManager.default.contentsOfDirectory(at: url, includingPropertiesForKeys: [.isDirectoryKey, .isSymbolicLinkKey])
            for child in children {
                try append(child, relative: relative + "/" + child.lastPathComponent,
                           destination: destination, staging: staging, into: &items)
            }
        } else {
            var record = try LocalFileImporter.importFile(url, into: staging)
            let parent = relative.split(separator: "/").dropLast().joined(separator: "/")
            record.destination = parent.isEmpty ? destination : destination + "/" + parent
            items.append(QueueItem(id: record.id, relativePath: relative, record: record))
        }
    }
}
