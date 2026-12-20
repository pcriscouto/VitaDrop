import Foundation

struct RemoteTreeOperation {
    struct File {
        let relativePath: String
        let hash: String
    }
    let client: TransferClient

    func execute(operation: String, source: String, target: String?) async throws {
        if let target {
            let from = source.lowercased(), to = target.lowercased()
            guard from != to, !to.hasPrefix(from + "/") else { throw TransferError.invalidName }
        }
        var directories = [""]
        var files: [File] = []
        var index = 0
        while index < directories.count {
            try Task.checkCancellation()
            let relative = directories[index]
            let folder = source + (relative.isEmpty ? "" : "/" + relative)
            var pageOffset = 0
            while true {
                let page = try await client.directories(folder, offset: pageOffset)
                for entry in page.entries {
                    let path = relative.isEmpty ? entry.name : relative + "/" + entry.name
                    if entry.directory { directories.append(path) }
                    else {
                        let info = try await client.fileInfo(source + "/" + path)
                        files.append(File(relativePath: path, hash: info.sha256))
                    }
                }
                if !page.more { break }
                pageOffset = page.next
            }
            index += 1
        }
        if let target {
            // Preserve the entire source until all destination files have been verified.
            do {
                _ = try await client.directories(target)
                throw TransferError.remote(409)
            } catch TransferError.remote(404) {}
            for relative in directories {
                try await client.makeDirectory(target + (relative.isEmpty ? "" : "/" + relative))
            }
            for file in files {
                try Task.checkCancellation()
                try await client.mutate("copy", id: operationID(), source: source + "/" + file.relativePath,
                                         target: target + "/" + file.relativePath, hash: file.hash)
            }
        }
        if operation == "move" || operation == "delete" {
            for file in files {
                try Task.checkCancellation()
                if let target {
                    let copy = try await client.fileInfo(target + "/" + file.relativePath)
                    guard copy.sha256 == file.hash else { throw TransferError.fileChanged }
                }
                try await client.mutate("delete", id: operationID(), source: source + "/" + file.relativePath,
                                         target: nil, hash: file.hash)
            }
            for relative in directories.reversed() {
                try await client.removeEmptyDirectory(source + (relative.isEmpty ? "" : "/" + relative))
            }
        }
    }

    private func operationID() -> String {
        UUID().uuidString.replacingOccurrences(of: "-", with: "").lowercased()
    }
}
